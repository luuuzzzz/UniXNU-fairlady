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
#define FAIRLADY_LIVE_VERSION      1U
#define FAIRLADY_LIVE_LOG_CAP      64U
#define FAIRLADY_LIVE_STAGE_LABEL  48U
#define FAIRLADY_LIVE_LOG_LABEL    32U
#define FAIRLADY_LIVE_REASON_LEN   96U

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
  char                last_label[FAIRLADY_LIVE_STAGE_LABEL];  // 0x110
  unsigned int        log_head;            // 0x140
  unsigned int        log_count;           // 0x144
  unsigned long long  stage_epoch;         // 0x148
  unsigned long long  last_stage_cntpct;   // 0x150
  unsigned int        hk_count;            // 0x158
  unsigned int        vf_ok_count;         // 0x15c
  unsigned int        vf_fail_count;       // 0x160
  unsigned int        fast_ok_count;       // 0x164
  unsigned int        recover_ok_count;    // 0x168
  unsigned int        sub_count;           // 0x16c
  unsigned int        substage;            // 0x170
  unsigned int        substage_pad;        // 0x174
  char                substage_label[FAIRLADY_LIVE_STAGE_LABEL]; // 0x178
  unsigned char       reserved_0[0x58];    // 0x1a8..0x1ff
  FAIRLADY_LIVE_LOG_ENTRY log[FAIRLADY_LIVE_LOG_CAP]; // 0x200..0xdff
  unsigned char       reserved_1[0x200];   // 0xe00..0xfff
} FAIRLADY_LIVE_MAILBOX;

#endif