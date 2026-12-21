/** @file
  fairlady v43: shared CPU0/CPU1 live observer mailbox ABI.

  This header is intentionally plain C (no EDK2 or kernel types) and is shared
  byte-for-byte between the UEFI resident loader and XNU's freestanding early
  screen code.  All fields are little-endian and naturally aligned.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FAIRLADY_LIVE_H_
#define FAIRLADY_LIVE_H_

#define FAIRLADY_LIVE_MAGIC        0x56494C46U /* memory bytes "FLIV" */
#define FAIRLADY_LIVE_VERSION      2U
#define FAIRLADY_LIVE_LOG_CAP      48U
#define FAIRLADY_LIVE_STAGE_LABEL  48U
#define FAIRLADY_LIVE_LOG_LABEL    32U
#define FAIRLADY_LIVE_REASON_LEN   1024U

#define FAIRLADY_LIVE_OWNER_LOADER  0U
#define FAIRLADY_LIVE_OWNER_RUNNING 1U
#define FAIRLADY_LIVE_OWNER_PANIC   2U

typedef struct {
  unsigned int        seq;
  unsigned int        stage;
  unsigned long long  time_cntpct;
  char                label[FAIRLADY_LIVE_LOG_LABEL];
} FAIRLADY_LIVE_LOG_ENTRY;

typedef struct {
  unsigned int        magic;               // 0x000
  unsigned short      version;             // 0x004
  unsigned short      size;                // 0x006
  unsigned int        owner;               // 0x008
  unsigned int        heartbeat;           // 0x00c
  unsigned int        stage;               // 0x010
  unsigned int        stage_count;         // 0x014
  unsigned long long  time_cntpct;         // 0x018
  unsigned long long  boot_args_pa;        // 0x020
  unsigned long long  kernel_pa;           // 0x028
  unsigned long long  live_pa;             // 0x030
  unsigned int        screen_ready;        // 0x038
  unsigned int        fb_width;            // 0x03c
  unsigned int        fb_height;           // 0x040
  unsigned int        fb_rowbytes;         // 0x044
  unsigned int        panic_count;         // 0x048
  unsigned int        fault_count;         // 0x04c
  unsigned int        banner_count;        // 0x050
  unsigned int        last_fault_kind;     // 0x054
  unsigned long long  last_fault_result;   // 0x058
  unsigned long long  esr;                 // 0x060
  unsigned long long  elr;                 // 0x068
  unsigned long long  far;                 // 0x070
  unsigned long long  spsr;                // 0x078
  char                stage_label[FAIRLADY_LIVE_STAGE_LABEL]; // 0x080
  char                panic_reason[FAIRLADY_LIVE_REASON_LEN]; // 0x0b0
  char                last_label[FAIRLADY_LIVE_STAGE_LABEL];  // 0x4b0
  unsigned int        log_head;            // 0x4e0
  unsigned int        log_count;           // 0x4e4
  unsigned long long  stage_epoch;         // 0x4e8
  unsigned long long  last_stage_cntpct;   // 0x4f0
  unsigned int        hk_count;            // 0x4f8
  unsigned int        vf_ok_count;         // 0x4fc
  unsigned int        vf_fail_count;       // 0x500
  unsigned int        fast_ok_count;       // 0x504
  unsigned int        recover_ok_count;    // 0x508
  unsigned int        sub_count;           // 0x50c
  unsigned int        substage;            // 0x510
  unsigned int        substage_pad;        // 0x514
  char                substage_label[FAIRLADY_LIVE_STAGE_LABEL]; // 0x518
  unsigned char       reserved_0[0x58];    // 0x548..0x59f
  FAIRLADY_LIVE_LOG_ENTRY log[FAIRLADY_LIVE_LOG_CAP]; // 0x5a0..0xe9f
  unsigned char       reserved_1[0x160];   // 0xea0..0xfff
} FAIRLADY_LIVE_MAILBOX;

#endif