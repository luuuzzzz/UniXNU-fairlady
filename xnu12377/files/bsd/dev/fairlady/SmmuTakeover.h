// SPDX-License-Identifier: BSD-2-Clause-Patent
// Plan before any SMMU write. Interface register facts: ARM SMMUv2.
struct UfsSmmuPlan {
  unsigned slot = 0xffffffffU, bank = 0, pages = 0;
  uint32_t smr = 0, s2cr = 0;
  bool reuse = false;
  const char *error = nullptr;
};
// ARM IHI 0062D.c sections 1.6 and 3.7: VA64=0 still rejects inputs above
// 32 bits with SCTLR.M=0. With VA64=1 the bypass range is bounded by all
// three hardware widths, not TCR2.PASize (which only limits translation).
static unsigned ufsSmmuAddressBits(unsigned code)
{
  switch (code) {
    case 0: return 32; case 1: return 36; case 2: return 40;
    case 3: return 42; case 4: return 44; case 5: return 48;
    default: return 0;
  }
}

// Read-only snapshot of apps SMMU geometry and stream-match groups. An exclusive
// exact mapping for our own stream may sit on any context bank after a warm
// bootloader/OS hand-off (not only the top eight banks); remember it so it is
// validated and reused directly instead of being mistaken for a conflict.
struct UfsSmmuScan {
  unsigned count = 0, banks = 0, pages = 0;
  unsigned lastFree = 0xffffffffU;
  unsigned matches = 0, matchSlot = 0xffffffffU;
  uint32_t matchSmr = 0, matchS2cr = 0;
  bool masked = false;
  const char *error = nullptr;
};

template <class Read>
static UfsSmmuScan scanUfsSmmu(uint16_t stream, uint64_t dma, uint64_t bytes, Read read)
{
  UfsSmmuScan s;
  uint32_t idr0 = read(0x20), idr2 = read(0x28);
  unsigned count = idr0 & 255;
  if (!(idr0 & (1U << 30)) || !(idr2 & (1U << 12))) {
    s.error = "SMMU AArch64 stage 1 unsupported"; return s;
  }
  for (unsigned shift = 0; shift <= 8; shift += 4) {
    unsigned bits = ufsSmmuAddressBits((idr2 >> shift) & 15);
    if (!bits || !bytes || dma >= (1ULL << bits) || bytes > (1ULL << bits) - dma) {
      s.error = "DMA exceeds SMMU address width"; return s;
    }
  }
  uint32_t idr1 = read(0x24);
  unsigned banks = idr1 & 255;
  s.pages = 1U << (((idr1 >> 28) & 7) + 1);
  if ((idr1 >> 31) || !count || s.pages > 128 || banks < 2 || banks > 128 ||
      (s.pages + banks) * 4096 > 0x100000) {
    s.error = "unsupported SMMU geometry"; return s;
  }
  if (count > 128) count = 128; // Firmware's reliably accessible groups only.
  s.count = count; s.banks = banks;
  for (unsigned i = 0; i < count; ++i) {
    uint32_t smr = read(0x800 + 4 * i);
    if (!(smr & 0x80000000U)) { s.lastFree = i; continue; }
    uint32_t s2cr = read(0xc00 + 4 * i);
    uint32_t mask = (smr >> 16) & 0x7fff;
    if (((smr ^ stream) & 0xffff & ~mask) != 0) continue;
    ++s.matches;
    if (s.matches == 1) { s.matchSlot = i; s.matchSmr = smr; s.matchS2cr = s2cr; }
    if (mask) s.masked = true;
  }
  return s;
}

// One fallback attempt with a context bank counted from the top. The caller
// tries lower banks when this one is held by another stream or translating.
template <class Read>
static UfsSmmuPlan planUfsSmmuBank(const UfsSmmuScan &s, Read read, unsigned bankFromTop)
{
  UfsSmmuPlan p;
  p.pages = s.pages;
  if (bankFromTop >= s.banks - 1) { p.error = "no free context bank"; return p; }
  p.bank = s.banks - 1 - bankFromTop;
  for (unsigned i = 0; i < s.count; ++i) {
    uint32_t smr = read(0x800 + 4 * i);
    if (!(smr & 0x80000000U)) continue;
    uint32_t s2cr = read(0xc00 + 4 * i);
    if (((s2cr >> 16) & 3) == 0 && (s2cr & 255) == p.bank) {
      p.slot = i; p.smr = smr; p.s2cr = s2cr;
      p.error = "reserved context bank already used"; return p;
    }
  }
  uint32_t sctlr = read((p.pages + p.bank) * 4096);
  if (sctlr & 1) { p.error = "reserved context bank not bypass"; return p; }
  p.slot = s.lastFree;
  if (p.slot == 0xffffffffU) p.error = "no free stream-match group";
  return p;
}

// The UFS stream's context bank: reuse an exclusive existing bypass mapping
// wherever firmware left it; otherwise allocate from the top bank down. A stream
// mapping left behind by an earlier run (or by another OS before a warm reset)
// can sit on a lower bank or hold the top bank for another stream; every reuse
// is still held to the same checks (one exact match, exclusive bank, translation
// and CBAR/CBA2R state validated, nothing written by the planner).
template <class Read>
static UfsSmmuPlan planUfsSmmuAttempts(uint16_t stream, uint64_t dma, uint64_t bytes, Read read, unsigned maxAttempts)
{
  UfsSmmuScan s = scanUfsSmmu(stream, dma, bytes, read);
  UfsSmmuPlan p;
  if (s.error) { p.error = s.error; return p; }
  p.pages = s.pages;
  if (s.matches) {
    p.slot = s.matchSlot; p.smr = s.matchSmr; p.s2cr = s.matchS2cr;
    p.bank = s.matchS2cr & 255;
    bool translate = ((s.matchS2cr >> 16) & 3) == 0;
    if (s.matches > 1 || s.masked || !translate || p.bank >= s.banks) {
      p.error = "conflicting UFS stream mapping"; return p;
    }
    for (unsigned i = 0; i < s.count; ++i) {
      if (i == p.slot) continue;
      uint32_t smr = read(0x800 + 4 * i);
      if (!(smr & 0x80000000U)) continue;
      uint32_t s2cr = read(0xc00 + 4 * i);
      if (((s2cr >> 16) & 3) == 0 && (s2cr & 255) == p.bank) {
        p.slot = i; p.smr = smr; p.s2cr = s2cr;
        p.error = "reserved context bank already used"; return p;
      }
    }
    uint32_t sctlr = read((p.pages + p.bank) * 4096);
    if (sctlr || read(0x1000 + 4 * p.bank) != 0x10000 ||
        (read(0x1800 + 4 * p.bank) & ~1U)) {
      p.error = "reserved context bank not bypass"; return p;
    }
    p.reuse = true;
    return p;
  }
  unsigned limit = maxAttempts;
  if (limit > s.banks - 1) limit = s.banks - 1;
  if (!limit) limit = 1;
  UfsSmmuPlan first = planUfsSmmuBank(s, read, 0);
  if (!first.error) return first;
  auto retryable = [](const char *e) {
    return !__builtin_strcmp(e, "reserved context bank already used") ||
           !__builtin_strcmp(e, "reserved context bank not bypass");
  };
  if (!retryable(first.error)) return first;
  for (unsigned attempt = 1; attempt < limit; ++attempt) {
    UfsSmmuPlan next = planUfsSmmuBank(s, read, attempt);
    if (!next.error) return next;
    if (!retryable(next.error)) break;
  }
  return first;
}

template <class Read>
static UfsSmmuPlan planUfsSmmu(uint16_t stream, uint64_t dma, uint64_t bytes, Read read)
{
  enum {kBankAttempts = 8};
  return planUfsSmmuAttempts(stream, dma, bytes, read, kBankAttempts);
}

// v41: if the firmware left our exact stream on a real translating context or a
// bank shared with another stream, do not touch that context. Hide only our SMR
// slot and mark the old bank occupied while planning a fresh bypass context;
// the caller then retargets only our SMR/S2CR to the new bank, preserving all
// other streams and the old bank's SCTLR/CBAR/CBA2R. A failed plan still keeps
// the original v40 error (and its smr/s2cr) for diagnostics.
struct UfsSmmuRetargetPlan {
  UfsSmmuPlan target;
  bool retarget = false;
  uint32_t oldSmr = 0, oldS2cr = 0;
  unsigned oldBank = 0;
  uint32_t oldSctlr = 0, oldCbar = 0, oldCba2r = 0;
};

template <class Read>
static UfsSmmuRetargetPlan planFairladySmmu(uint16_t stream, uint64_t dma, uint64_t bytes, Read read)
{
  UfsSmmuRetargetPlan result;
  result.target = planUfsSmmu(stream, dma, bytes, read);
  if (!result.target.error) return result;
  bool retryable = !__builtin_strcmp(result.target.error, "reserved context bank not bypass") ||
                   !__builtin_strcmp(result.target.error, "reserved context bank already used");
  if (!retryable) return result;
  UfsSmmuScan s = scanUfsSmmu(stream, dma, bytes, read);
  if (s.error || s.matches != 1 || s.masked || s.matchSlot == 0xffffffffU) return result;
  uint32_t oldRoute = s.matchS2cr;
  unsigned oldBank = oldRoute & 255;
  if (((oldRoute >> 16) & 3) != 0 || oldBank >= s.banks) return result;
  // Hide the exact SMR slot and make the old bank unusable to the planner. All
  // other streams stay visible, so shared banks remain unavailable as well.
  auto planningRead = [&](unsigned at) -> uint32_t {
    if (at == 0x800 + 4 * s.matchSlot) return 0;
    if (at == (s.pages + oldBank) * 4096) return read(at) | 1U;
    return read(at);
  };
  // Search every bank except bank 0: the top eight may all belong to firmware
  // (display/GPU/secure contexts) on this SoC.
  UfsSmmuPlan target = planUfsSmmuAttempts(stream, dma, bytes, planningRead, s.banks - 1);
  if (target.error || target.reuse || target.bank == oldBank) return result;
  target.slot = s.matchSlot;
  target.smr = s.matchSmr;
  target.s2cr = oldRoute;
  result.target = target;
  result.retarget = true;
  result.oldSmr = s.matchSmr;
  result.oldS2cr = oldRoute;
  result.oldBank = oldBank;
  result.oldSctlr = read((s.pages + oldBank) * 4096);
  result.oldCbar = read(0x1000 + 4 * oldBank);
  result.oldCba2r = read(0x1800 + 4 * oldBank);
  return result;
}

// The caller must first quiesce the UFS queue. The planner refuses other
// streams sharing this bank and enabled translation; no live context is
// disabled here. Write callbacks must complete an MMIO barrier before return.
template <class Read, class Write>
static const char *configureUfsSmmu(const UfsSmmuPlan &p, uint16_t stream, Read read, Write write)
{
  if (p.error) return p.error;
  unsigned cb = (p.pages + p.bank) * 4096;
  if (!p.reuse) write(cb, 0);
  if (read(cb) != 0) return "SMMU bypass disable readback";
  // Set VA64 before exposing a newly allocated stream. Repair an exclusive
  // existing 32-bit bypass too; do not silently reuse the faulty state.
  if (read(0x1800 + 4 * p.bank) != 1) write(0x1800 + 4 * p.bank, 1);
  if (!p.reuse) write(0x1000 + 4 * p.bank, 0x10000);
  if (read(0x1800 + 4 * p.bank) != 1 || read(0x1000 + 4 * p.bank) != 0x10000 || read(cb) != 0)
    return "SMMU VA64 bypass readback";
  if (!p.reuse) {
    write(0xc00 + 4 * p.slot, p.bank);
    if (read(0xc00 + 4 * p.slot) != p.bank) return "SMMU stream context readback";
    write(0x800 + 4 * p.slot, 0x80000000U | stream);
  }
  if (read(0x800 + 4 * p.slot) != (0x80000000U | stream) ||
      read(0xc00 + 4 * p.slot) != p.bank)
    return "SMMU stream mapping readback";
  return nullptr;
}

template <class Read, class Write>
static const char *configureFairladySmmu(const UfsSmmuRetargetPlan &p, uint16_t stream, Read read, Write write)
{
  if (p.target.error) return p.target.error;
  if (p.retarget &&
      (read(0x800 + 4 * p.target.slot) != p.oldSmr ||
       read(0xc00 + 4 * p.target.slot) != p.oldS2cr))
    return "UFS stream changed since planning";
  const char *failure = configureUfsSmmu(p.target, stream, read, write);
  if (failure) return failure;
  if (p.retarget) {
    if (read(0x800 + 4 * p.target.slot) != (0x80000000U | stream) ||
        read(0xc00 + 4 * p.target.slot) != p.target.bank)
      return "SMMU stream mapping readback";
    if (read((p.target.pages + p.oldBank) * 4096) != p.oldSctlr ||
        read(0x1000 + 4 * p.oldBank) != p.oldCbar ||
        read(0x1800 + 4 * p.oldBank) != p.oldCba2r)
      return "preserved SMMU context changed";
  }
  return nullptr;
}