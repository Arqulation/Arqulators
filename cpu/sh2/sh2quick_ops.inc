/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The quick loop's handlers (sh2quick.inc): one for each instruction that has its own, and the table by
 * sh2_opdefs.inc's numbers, where the rest go to QSlow. Included twice, for each. */
#ifdef QUICK_TABLE
	&&QSlow, &&Q0x01, &&Q0x02, &&Q0x03, &&Q0x04, &&Q0x05, &&Q0x06, &&Q0x07,
	&&Q0x08, &&Q0x09, &&Q0x0a, &&Q0x0b, &&Q0x0c, &&Q0x0d, &&Q0x0e, &&Q0x0f,
	&&Q0x10, &&Q0x11, &&Q0x12, &&Q0x13, &&Q0x14, &&Q0x15, &&Q0x16, &&Q0x17,
	&&Q0x18, &&Q0x19, &&Q0x1a, &&Q0x1b, &&Q0x1c, &&Q0x1d, &&Q0x1e, &&Q0x1f,
	&&Q0x20, &&Q0x21, &&Q0x22, &&Q0x23, &&Q0x24, &&Q0x25, &&Q0x26, &&Q0x27,
	&&Q0x28, &&Q0x29, &&Q0x2a, &&Q0x2b, &&Q0x2c, &&Q0x2d, &&Q0x2e, &&Q0x2f,
	&&Q0x30, &&Q0x31, &&Q0x32, &&Q0x33, &&Q0x34, &&Q0x35, &&Q0x36, &&Q0x37,
	&&Q0x38, &&Q0x39, &&Q0x3a, &&Q0x3b, &&Q0x3c, &&Q0x3d, &&Q0x3e, &&Q0x3f,
	&&Q0x40, &&Q0x41, &&Q0x42, &&Q0x43, &&Q0x44, &&Q0x45, &&Q0x46, &&Q0x47,
	&&Q0x48, &&Q0x49, &&Q0x4a, &&Q0x4b, &&Q0x4c, &&Q0x4d, &&Q0x4e, &&Q0x4f,
	&&QSlow, &&Q0x51, &&Q0x52, &&Q0x53, &&Q0x54, &&Q0x55, &&Q0x56, &&Q0x57,
	&&Q0x58, &&Q0x59, &&Q0x5a, &&Q0x5b, &&Q0x5c, &&Q0x5d, &&Q0x5e, &&Q0x5f,
	&&Q0x60, &&Q0x61, &&Q0x62, &&Q0x63, &&Q0x64, &&Q0x65, &&Q0x66, &&Q0x67,
	&&Q0x68, &&Q0x69, &&Q0x6a, &&Q0x6b, &&Q0x6c, &&Q0x6d, &&Q0x6e, &&Q0x6f,
	&&Q0x70, &&QSlow, &&QSlow, &&Q0x73, &&Q0x74, &&Q0x75, &&QSlow, &&Q0x77,
	&&QSlow, &&QSlow, &&QSlow, &&Q0x7b, &&Q0x7c, &&QSlow, &&QSlow, &&QSlow,
	&&QSlow, &&Q0x01, &&Q0x02, &&Q0x03, &&Q0x04, &&Q0x05, &&Q0x06, &&Q0x07,
	&&Q0x08, &&Q0x09, &&Q0x0a, &&Q0x0b, &&Q0x0c, &&Q0x0d, &&Q0x0e, &&Q0x0f,
	&&Q0x10, &&Q0x11, &&Q0x12, &&Q0x13, &&Q0x14, &&Q0x15, &&Q0x16, &&Q0x17,
	&&Q0x18, &&Q0x19, &&Q0x1a, &&Q0x1b, &&Q0x1c, &&Q0x1d, &&Q0x1e, &&Q0x1f,
	&&Q0x20, &&Q0x21, &&Q0x22, &&Q0x23, &&Q0x24, &&Q0x25, &&Q0x26, &&Q0x27,
	&&Q0x28, &&Q0x29, &&Q0x2a, &&Q0x2b, &&Q0x2c, &&Q0x2d, &&Q0x2e, &&Q0x2f,
	&&Q0x30, &&Q0x31, &&Q0x32, &&Q0x33, &&Q0x34, &&Q0x35, &&Q0x36, &&Q0x37,
	&&Q0x38, &&Q0x39, &&Q0x3a, &&Q0x3b, &&Q0x3c, &&Q0x3d, &&Q0x3e, &&Q0x3f,
	&&Q0x40, &&Q0x41, &&Q0x42, &&Q0x43, &&Q0x44, &&Q0x45, &&Q0x46, &&Q0x47,
	&&Q0x48, &&Q0x49, &&Q0x4a, &&Q0x4b, &&Q0x4c, &&Q0x4d, &&Q0x4e, &&Q0x4f,
	&&QSlow, &&Q0x51, &&Q0x52, &&Q0x53, &&Q0x54, &&Q0x55, &&Q0x56, &&Q0x57,
	&&Q0x58, &&Q0x59, &&Q0x5a, &&Q0x5b, &&Q0x5c, &&Q0x5d, &&Q0x5e, &&Q0x5f,
	&&Q0x60, &&Q0x61, &&Q0x62, &&Q0x63, &&QSlow, &&QSlow, &&QSlow, &&QSlow,
	&&QSlow, &&QSlow, &&QSlow, &&QSlow, &&QSlow, &&QSlow, &&QSlow, &&Q0x6f,
	&&Q0x70, &&QSlow, &&QSlow, &&Q0x73, &&Q0x74, &&Q0x75, &&QSlow, &&Q0x77,
	&&QSlow, &&QSlow, &&QSlow, &&Q0x7b, &&Q0x7c, &&QSlow, &&QSlow, &&QSlow,
#else
// MOV_IMM_REG
#define QUICK_OP 0x01
#include "sh2quick_op.inc"
// MOV_W_PCREL_REG
#define QUICK_OP 0x02
#include "sh2quick_op.inc"
// MOV_L_PCREL_REG
#define QUICK_OP 0x03
#include "sh2quick_op.inc"
// MOV_REG_REG
#define QUICK_OP 0x04
#include "sh2quick_op.inc"
// MOV_B_REG_REGINDIR
#define QUICK_OP 0x05
#include "sh2quick_op.inc"
// MOV_W_REG_REGINDIR
#define QUICK_OP 0x06
#include "sh2quick_op.inc"
// MOV_L_REG_REGINDIR
#define QUICK_OP 0x07
#include "sh2quick_op.inc"
// MOV_B_REGINDIR_REG
#define QUICK_OP 0x08
#include "sh2quick_op.inc"
// MOV_W_REGINDIR_REG
#define QUICK_OP 0x09
#include "sh2quick_op.inc"
// MOV_L_REGINDIR_REG
#define QUICK_OP 0x0a
#include "sh2quick_op.inc"
// MOV_B_REG_REGINDIRPD
#define QUICK_OP 0x0b
#include "sh2quick_op.inc"
// MOV_W_REG_REGINDIRPD
#define QUICK_OP 0x0c
#include "sh2quick_op.inc"
// MOV_L_REG_REGINDIRPD
#define QUICK_OP 0x0d
#include "sh2quick_op.inc"
// MOV_B_REGINDIRPI_REG
#define QUICK_OP 0x0e
#include "sh2quick_op.inc"
// MOV_W_REGINDIRPI_REG
#define QUICK_OP 0x0f
#include "sh2quick_op.inc"
// MOV_L_REGINDIRPI_REG
#define QUICK_OP 0x10
#include "sh2quick_op.inc"
// MOV_B_REG0_REGINDIRDISP
#define QUICK_OP 0x11
#include "sh2quick_op.inc"
// MOV_W_REG0_REGINDIRDISP
#define QUICK_OP 0x12
#include "sh2quick_op.inc"
// MOV_L_REG_REGINDIRDISP
#define QUICK_OP 0x13
#include "sh2quick_op.inc"
// MOV_B_REGINDIRDISP_REG0
#define QUICK_OP 0x14
#include "sh2quick_op.inc"
// MOV_W_REGINDIRDISP_REG0
#define QUICK_OP 0x15
#include "sh2quick_op.inc"
// MOV_L_REGINDIRDISP_REG
#define QUICK_OP 0x16
#include "sh2quick_op.inc"
// MOV_B_REG_IDXREGINDIR
#define QUICK_OP 0x17
#include "sh2quick_op.inc"
// MOV_W_REG_IDXREGINDIR
#define QUICK_OP 0x18
#include "sh2quick_op.inc"
// MOV_L_REG_IDXREGINDIR
#define QUICK_OP 0x19
#include "sh2quick_op.inc"
// MOV_B_IDXREGINDIR_REG
#define QUICK_OP 0x1a
#include "sh2quick_op.inc"
// MOV_W_IDXREGINDIR_REG
#define QUICK_OP 0x1b
#include "sh2quick_op.inc"
// MOV_L_IDXREGINDIR_REG
#define QUICK_OP 0x1c
#include "sh2quick_op.inc"
// MOV_B_REG0_GBRINDIRDISP
#define QUICK_OP 0x1d
#include "sh2quick_op.inc"
// MOV_W_REG0_GBRINDIRDISP
#define QUICK_OP 0x1e
#include "sh2quick_op.inc"
// MOV_L_REG0_GBRINDIRDISP
#define QUICK_OP 0x1f
#include "sh2quick_op.inc"
// MOV_B_GBRINDIRDISP_REG0
#define QUICK_OP 0x20
#include "sh2quick_op.inc"
// MOV_W_GBRINDIRDISP_REG0
#define QUICK_OP 0x21
#include "sh2quick_op.inc"
// MOV_L_GBRINDIRDISP_REG0
#define QUICK_OP 0x22
#include "sh2quick_op.inc"
// MOVA_PCREL_REG0
#define QUICK_OP 0x23
#include "sh2quick_op.inc"
// MOVT_REG
#define QUICK_OP 0x24
#include "sh2quick_op.inc"
// SWAP_B_REG_REG
#define QUICK_OP 0x25
#include "sh2quick_op.inc"
// SWAP_W_REG_REG
#define QUICK_OP 0x26
#include "sh2quick_op.inc"
// XTRCT_REG_REG
#define QUICK_OP 0x27
#include "sh2quick_op.inc"
// ADD_REG_REG
#define QUICK_OP 0x28
#include "sh2quick_op.inc"
// ADD_IMM_REG
#define QUICK_OP 0x29
#include "sh2quick_op.inc"
// ADDC_REG_REG
#define QUICK_OP 0x2a
#include "sh2quick_op.inc"
// ADDV_REG_REG
#define QUICK_OP 0x2b
#include "sh2quick_op.inc"
// CMP_EQ_IMM_REG0
#define QUICK_OP 0x2c
#include "sh2quick_op.inc"
// CMP_EQ_REG_REG
#define QUICK_OP 0x2d
#include "sh2quick_op.inc"
// CMP_HS_REG_REG
#define QUICK_OP 0x2e
#include "sh2quick_op.inc"
// CMP_GE_REG_REG
#define QUICK_OP 0x2f
#include "sh2quick_op.inc"
// CMP_HI_REG_REG
#define QUICK_OP 0x30
#include "sh2quick_op.inc"
// CMP_GT_REG_REG
#define QUICK_OP 0x31
#include "sh2quick_op.inc"
// CMP_PZ_REG
#define QUICK_OP 0x32
#include "sh2quick_op.inc"
// CMP_PL_REG
#define QUICK_OP 0x33
#include "sh2quick_op.inc"
// CMP_STR_REG_REG
#define QUICK_OP 0x34
#include "sh2quick_op.inc"
// DIV1_REG_REG
#define QUICK_OP 0x35
#include "sh2quick_op.inc"
// DIV0S_REG_REG
#define QUICK_OP 0x36
#include "sh2quick_op.inc"
// DIV0U
#define QUICK_OP 0x37
#include "sh2quick_op.inc"
// DMULS_L_REG_REG
#define QUICK_OP 0x38
#include "sh2quick_op.inc"
// DMULU_L_REG_REG
#define QUICK_OP 0x39
#include "sh2quick_op.inc"
// DT
#define QUICK_OP 0x3a
#include "sh2quick_op.inc"
// EXTS_B_REG_REG
#define QUICK_OP 0x3b
#include "sh2quick_op.inc"
// EXTS_W_REG_REG
#define QUICK_OP 0x3c
#include "sh2quick_op.inc"
// EXTU_B_REG_REG
#define QUICK_OP 0x3d
#include "sh2quick_op.inc"
// EXTU_W_REG_REG
#define QUICK_OP 0x3e
#include "sh2quick_op.inc"
// MAC_L
#define QUICK_OP 0x3f
#include "sh2quick_op.inc"
// MAC_W
#define QUICK_OP 0x40
#include "sh2quick_op.inc"
// MUL_L_REG_REG
#define QUICK_OP 0x41
#include "sh2quick_op.inc"
// MULS_W_REG_REG
#define QUICK_OP 0x42
#include "sh2quick_op.inc"
// MULU_W_REG_REG
#define QUICK_OP 0x43
#include "sh2quick_op.inc"
// NEG_REG_REG
#define QUICK_OP 0x44
#include "sh2quick_op.inc"
// NEGC_REG_REG
#define QUICK_OP 0x45
#include "sh2quick_op.inc"
// SUB_REG_REG
#define QUICK_OP 0x46
#include "sh2quick_op.inc"
// SUBC_REG_REG
#define QUICK_OP 0x47
#include "sh2quick_op.inc"
// SUBV_REG_REG
#define QUICK_OP 0x48
#include "sh2quick_op.inc"
// AND_REG_REG
#define QUICK_OP 0x49
#include "sh2quick_op.inc"
// AND_IMM_REG0
#define QUICK_OP 0x4a
#include "sh2quick_op.inc"
// AND_B_IMM_IDXGBRINDIR
#define QUICK_OP 0x4b
#include "sh2quick_op.inc"
// NOT_REG_REG
#define QUICK_OP 0x4c
#include "sh2quick_op.inc"
// OR_REG_REG
#define QUICK_OP 0x4d
#include "sh2quick_op.inc"
// OR_IMM_REG0
#define QUICK_OP 0x4e
#include "sh2quick_op.inc"
// OR_B_IMM_IDXGBRINDIR
#define QUICK_OP 0x4f
#include "sh2quick_op.inc"
// TST_REG_REG
#define QUICK_OP 0x51
#include "sh2quick_op.inc"
// TST_IMM_REG0
#define QUICK_OP 0x52
#include "sh2quick_op.inc"
// TST_B_IMM_IDXGBRINDIR
#define QUICK_OP 0x53
#include "sh2quick_op.inc"
// XOR_REG_REG
#define QUICK_OP 0x54
#include "sh2quick_op.inc"
// XOR_IMM_REG0
#define QUICK_OP 0x55
#include "sh2quick_op.inc"
// XOR_B_IMM_IDXGBRINDIR
#define QUICK_OP 0x56
#include "sh2quick_op.inc"
// ROTL_REG
#define QUICK_OP 0x57
#include "sh2quick_op.inc"
// ROTR_REG
#define QUICK_OP 0x58
#include "sh2quick_op.inc"
// ROTCL_REG
#define QUICK_OP 0x59
#include "sh2quick_op.inc"
// ROTCR_REG
#define QUICK_OP 0x5a
#include "sh2quick_op.inc"
// SHAR_REG
#define QUICK_OP 0x5b
#include "sh2quick_op.inc"
// SHLL_REG
#define QUICK_OP 0x5c
#include "sh2quick_op.inc"
// SHLR_REG
#define QUICK_OP 0x5d
#include "sh2quick_op.inc"
// SHLL2_REG
#define QUICK_OP 0x5e
#include "sh2quick_op.inc"
// SHLR2_REG
#define QUICK_OP 0x5f
#include "sh2quick_op.inc"
// SHLL8_REG
#define QUICK_OP 0x60
#include "sh2quick_op.inc"
// SHLR8_REG
#define QUICK_OP 0x61
#include "sh2quick_op.inc"
// SHLL16_REG
#define QUICK_OP 0x62
#include "sh2quick_op.inc"
// SHLR16_REG
#define QUICK_OP 0x63
#include "sh2quick_op.inc"
// BF
#define QUICK_OP 0x64
#include "sh2quick_op.inc"
// BF_S
#define QUICK_OP 0x65
#include "sh2quick_op.inc"
// BT
#define QUICK_OP 0x66
#include "sh2quick_op.inc"
// BT_S
#define QUICK_OP 0x67
#include "sh2quick_op.inc"
// BRA
#define QUICK_OP 0x68
#include "sh2quick_op.inc"
// BRAF_REG
#define QUICK_OP 0x69
#include "sh2quick_op.inc"
// BSR
#define QUICK_OP 0x6a
#include "sh2quick_op.inc"
// BSRF_REG
#define QUICK_OP 0x6b
#include "sh2quick_op.inc"
// JMP_REGINDIR
#define QUICK_OP 0x6c
#include "sh2quick_op.inc"
// JSR_REGINDIR
#define QUICK_OP 0x6d
#include "sh2quick_op.inc"
// RTS
#define QUICK_OP 0x6e
#include "sh2quick_op.inc"
// CLRT
#define QUICK_OP 0x6f
#include "sh2quick_op.inc"
// CLRMAC
#define QUICK_OP 0x70
#include "sh2quick_op.inc"
// LDS
#define QUICK_OP 0x73
#include "sh2quick_op.inc"
// LDS_L
#define QUICK_OP 0x74
#include "sh2quick_op.inc"
// NOP
#define QUICK_OP 0x75
#include "sh2quick_op.inc"
// SETT
#define QUICK_OP 0x77
#include "sh2quick_op.inc"
// STS
#define QUICK_OP 0x7b
#include "sh2quick_op.inc"
// STS_L
#define QUICK_OP 0x7c
#include "sh2quick_op.inc"
#endif
