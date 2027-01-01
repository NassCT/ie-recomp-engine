#pragma once
typedef unsigned char u8; typedef signed char s8; typedef unsigned short u16; typedef signed short s16;
typedef unsigned int u32; typedef signed int s32; typedef unsigned long long u64; typedef signed long long s64;
typedef s32 fx32; typedef s16 fx16; typedef s64 fx64; typedef int BOOL; typedef volatile u16 vu16; typedef volatile u32 vu32; typedef volatile u8 vu8;
#define TRUE 1
#define FALSE 0
#ifndef NULL
#define NULL ((void *)0)
#endif
#define FX32_ONE 4096
#define REG8(a) (*(vu8 *)(a))
#define REG16(a) (*(vu16 *)(a))
#define REG32(a) (*(vu32 *)(a))
#define AT(type, p, off) (*(type *)((u8 *)(p) + (off)))
