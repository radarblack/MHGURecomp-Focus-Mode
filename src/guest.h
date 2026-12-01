#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define FM_GUEST_BASE 0x10000000000ull
#define FM_GPTR(a) ((void *)(uintptr_t)(FM_GUEST_BASE + (uint32_t)(a)))
#define FM_FN_PL_UPDATE 0x4a79ccu
#define FM_PL_UPDATE_PROLOGUE 0xe92d4ff0u
#define FM_FN_PL_STATUS 0x49b8e8u
#define FM_PL_STATUS_PROLOGUE 0xe92d4ff0u
#define FM_FN_AIM_FLAG 0x4f7f38u
#define FM_AIM_FLAG_PROLOGUE 0xe92d4830u
#define FM_G_SGAMECONTROL 0x1a8ca48u
#define FM_GC_SLOT 0x30u
#define FM_G_SPLAYER 0x1a85b58u
#define FM_SP_PLAYERS 0x1cu
#define FM_PL_ZONE 0x1054u
#define FM_PL_SIZE 0x3400u
#define FM_PL_BUSY 0x13ccu
#define FM_PL_PAD_HELD 0x13f4u
#define FM_PL_PAD_TRIG 0x13f8u
#define FM_PL_REQ0 0x1424u
#define FM_PL_REQ1 0x1428u
#define FM_PL_HELD0 0x1434u
#define FM_PL_HELD1 0x1438u
#define FM_PL_STICK 0x1444u
#define FM_PL_TIMER_A 0x144cu
#define FM_PL_TIMER_B 0x1450u
#define FM_PL_STATE_A 0x1454u
#define FM_PL_STATE_B 0x1458u
#define FM_PL_AIM_YAW 0x14a0u
#define FM_PL_AIM_PITCH 0x14b8u
#define FM_PL_ACT_ST 0x2506u
#define FM_PL_ACT_NO 0x250au
#define FM_PL_FLAGS 0x2770u
#define FM_PL_ACTFLAG0 0x2840u
#define FM_PL_ACTFLAG1 0x2844u
#define FM_PL_IG_FLAG 0x3338u
#define FM_PL_IG_TIMER0 0x3348u
#define FM_PL_IG_TIMER1 0x334cu

bool fm_guest_readable(uint32_t address, uint32_t length, bool write_access);
static inline uint8_t fm_ld8(uint32_t a) { return *(const uint8_t *)FM_GPTR(a); }
static inline uint16_t fm_ld16(uint32_t a) { uint16_t v; memcpy(&v, FM_GPTR(a), sizeof v); return v; }
static inline uint32_t fm_ld32(uint32_t a) { uint32_t v; memcpy(&v, FM_GPTR(a), sizeof v); return v; }
static inline float fm_ldf(uint32_t a) { float v; memcpy(&v, FM_GPTR(a), sizeof v); return v; }
