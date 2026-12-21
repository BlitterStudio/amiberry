#include "sysconfig.h"
#if defined(JIT)
#include "sysdeps.h"
#include "options.h"
#include "uae/memory.h"
#include "readcpu.h"
#include "newcpu.h"
#include "comptbl_arm.h"
#include "debug.h"
extern const struct comptbl op_smalltbl_0_comp_ff[] = { { op_0_0_comp_ff, 0, 0x00000002 }, /* OR */
{ op_10_0_comp_ff, 16, 0x00000002 }, /* OR */
{ op_18_0_comp_ff, 24, 0x00000002 }, /* OR */
{ op_20_0_comp_ff, 32, 0x00000002 }, /* OR */
{ op_28_0_comp_ff, 40, 0x00000002 }, /* OR */
{ op_30_0_comp_ff, 48, 0x00000002 }, /* OR */
{ op_38_0_comp_ff, 56, 0x00000002 }, /* OR */
{ op_39_0_comp_ff, 57, 0x00000002 }, /* OR */
{ op_3c_0_comp_ff, 60, 0x00000002 }, /* ORSR */
{ op_40_0_comp_ff, 64, 0x00000002 }, /* OR */
{ op_50_0_comp_ff, 80, 0x00000002 }, /* OR */
{ op_58_0_comp_ff, 88, 0x00000002 }, /* OR */
{ op_60_0_comp_ff, 96, 0x00000002 }, /* OR */
{ op_68_0_comp_ff, 104, 0x00000002 }, /* OR */
{ op_70_0_comp_ff, 112, 0x00000002 }, /* OR */
{ op_78_0_comp_ff, 120, 0x00000002 }, /* OR */
{ op_79_0_comp_ff, 121, 0x00000002 }, /* OR */
{ NULL, 124, 0x00000002 }, /* ORSR */
{ op_80_0_comp_ff, 128, 0x00000002 }, /* OR */
{ op_90_0_comp_ff, 144, 0x00000002 }, /* OR */
{ op_98_0_comp_ff, 152, 0x00000002 }, /* OR */
{ op_a0_0_comp_ff, 160, 0x00000002 }, /* OR */
{ op_a8_0_comp_ff, 168, 0x00000002 }, /* OR */
{ op_b0_0_comp_ff, 176, 0x00000002 }, /* OR */
{ op_b8_0_comp_ff, 184, 0x00000002 }, /* OR */
{ op_b9_0_comp_ff, 185, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_00d0_0_comp_ff, 208, 0x00000003 }, /* CHK2 */
#else
{ NULL, 208, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00e8_0_comp_ff, 232, 0x00000003 }, /* CHK2 */
#else
{ NULL, 232, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f0_0_comp_ff, 240, 0x00000003 }, /* CHK2 */
#else
{ NULL, 240, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f8_0_comp_ff, 248, 0x00000003 }, /* CHK2 */
#else
{ NULL, 248, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f9_0_comp_ff, 249, 0x00000003 }, /* CHK2 */
#else
{ NULL, 249, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00fa_0_comp_ff, 250, 0x00000003 }, /* CHK2 */
#else
{ NULL, 250, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00fb_0_comp_ff, 251, 0x00000003 }, /* CHK2 */
#else
{ NULL, 251, 0x00000001 }, /* CHK2 */
#endif
{ op_100_0_comp_ff, 256, 0x00000000 }, /* BTST */
#ifdef CPU_AARCH64
{ op_0108_0_comp_ff, 264, 0x00000003 }, /* MVPMR */
#else
{ NULL, 264, 0x00000001 }, /* MVPMR */
#endif
{ op_110_0_comp_ff, 272, 0x00000000 }, /* BTST */
{ op_118_0_comp_ff, 280, 0x00000000 }, /* BTST */
{ op_120_0_comp_ff, 288, 0x00000000 }, /* BTST */
{ op_128_0_comp_ff, 296, 0x00000002 }, /* BTST */
{ op_130_0_comp_ff, 304, 0x00000002 }, /* BTST */
{ op_138_0_comp_ff, 312, 0x00000002 }, /* BTST */
{ op_139_0_comp_ff, 313, 0x00000002 }, /* BTST */
{ op_13a_0_comp_ff, 314, 0x00000002 }, /* BTST */
{ op_13b_0_comp_ff, 315, 0x00000002 }, /* BTST */
{ op_13c_0_comp_ff, 316, 0x00000002 }, /* BTST */
{ op_140_0_comp_ff, 320, 0x00000000 }, /* BCHG */
#ifdef CPU_AARCH64
{ op_0148_0_comp_ff, 328, 0x00000003 }, /* MVPMR */
#else
{ NULL, 328, 0x00000001 }, /* MVPMR */
#endif
{ op_150_0_comp_ff, 336, 0x00000000 }, /* BCHG */
{ op_158_0_comp_ff, 344, 0x00000000 }, /* BCHG */
{ op_160_0_comp_ff, 352, 0x00000000 }, /* BCHG */
{ op_168_0_comp_ff, 360, 0x00000002 }, /* BCHG */
{ op_170_0_comp_ff, 368, 0x00000002 }, /* BCHG */
{ op_178_0_comp_ff, 376, 0x00000002 }, /* BCHG */
{ op_179_0_comp_ff, 377, 0x00000002 }, /* BCHG */
{ op_180_0_comp_ff, 384, 0x00000000 }, /* BCLR */
#ifdef CPU_AARCH64
{ op_0188_0_comp_ff, 392, 0x00000003 }, /* MVPRM */
#else
{ NULL, 392, 0x00000001 }, /* MVPRM */
#endif
{ op_190_0_comp_ff, 400, 0x00000000 }, /* BCLR */
{ op_198_0_comp_ff, 408, 0x00000000 }, /* BCLR */
{ op_1a0_0_comp_ff, 416, 0x00000000 }, /* BCLR */
{ op_1a8_0_comp_ff, 424, 0x00000002 }, /* BCLR */
{ op_1b0_0_comp_ff, 432, 0x00000002 }, /* BCLR */
{ op_1b8_0_comp_ff, 440, 0x00000002 }, /* BCLR */
{ op_1b9_0_comp_ff, 441, 0x00000002 }, /* BCLR */
{ op_1c0_0_comp_ff, 448, 0x00000000 }, /* BSET */
#ifdef CPU_AARCH64
{ op_01c8_0_comp_ff, 456, 0x00000003 }, /* MVPRM */
#else
{ NULL, 456, 0x00000001 }, /* MVPRM */
#endif
{ op_1d0_0_comp_ff, 464, 0x00000000 }, /* BSET */
{ op_1d8_0_comp_ff, 472, 0x00000000 }, /* BSET */
{ op_1e0_0_comp_ff, 480, 0x00000000 }, /* BSET */
{ op_1e8_0_comp_ff, 488, 0x00000002 }, /* BSET */
{ op_1f0_0_comp_ff, 496, 0x00000002 }, /* BSET */
{ op_1f8_0_comp_ff, 504, 0x00000002 }, /* BSET */
{ op_1f9_0_comp_ff, 505, 0x00000002 }, /* BSET */
{ op_200_0_comp_ff, 512, 0x00000002 }, /* AND */
{ op_210_0_comp_ff, 528, 0x00000002 }, /* AND */
{ op_218_0_comp_ff, 536, 0x00000002 }, /* AND */
{ op_220_0_comp_ff, 544, 0x00000002 }, /* AND */
{ op_228_0_comp_ff, 552, 0x00000002 }, /* AND */
{ op_230_0_comp_ff, 560, 0x00000002 }, /* AND */
{ op_238_0_comp_ff, 568, 0x00000002 }, /* AND */
{ op_239_0_comp_ff, 569, 0x00000002 }, /* AND */
{ op_23c_0_comp_ff, 572, 0x00000002 }, /* ANDSR */
{ op_240_0_comp_ff, 576, 0x00000002 }, /* AND */
{ op_250_0_comp_ff, 592, 0x00000002 }, /* AND */
{ op_258_0_comp_ff, 600, 0x00000002 }, /* AND */
{ op_260_0_comp_ff, 608, 0x00000002 }, /* AND */
{ op_268_0_comp_ff, 616, 0x00000002 }, /* AND */
{ op_270_0_comp_ff, 624, 0x00000002 }, /* AND */
{ op_278_0_comp_ff, 632, 0x00000002 }, /* AND */
{ op_279_0_comp_ff, 633, 0x00000002 }, /* AND */
{ NULL, 636, 0x00000002 }, /* ANDSR */
{ op_280_0_comp_ff, 640, 0x00000002 }, /* AND */
{ op_290_0_comp_ff, 656, 0x00000002 }, /* AND */
{ op_298_0_comp_ff, 664, 0x00000002 }, /* AND */
{ op_2a0_0_comp_ff, 672, 0x00000002 }, /* AND */
{ op_2a8_0_comp_ff, 680, 0x00000002 }, /* AND */
{ op_2b0_0_comp_ff, 688, 0x00000002 }, /* AND */
{ op_2b8_0_comp_ff, 696, 0x00000002 }, /* AND */
{ op_2b9_0_comp_ff, 697, 0x00000002 }, /* AND */
#ifdef CPU_AARCH64
{ op_02d0_0_comp_ff, 720, 0x00000003 }, /* CHK2 */
#else
{ NULL, 720, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02e8_0_comp_ff, 744, 0x00000003 }, /* CHK2 */
#else
{ NULL, 744, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f0_0_comp_ff, 752, 0x00000003 }, /* CHK2 */
#else
{ NULL, 752, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f8_0_comp_ff, 760, 0x00000003 }, /* CHK2 */
#else
{ NULL, 760, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f9_0_comp_ff, 761, 0x00000003 }, /* CHK2 */
#else
{ NULL, 761, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02fa_0_comp_ff, 762, 0x00000003 }, /* CHK2 */
#else
{ NULL, 762, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02fb_0_comp_ff, 763, 0x00000003 }, /* CHK2 */
#else
{ NULL, 763, 0x00000001 }, /* CHK2 */
#endif
{ op_400_0_comp_ff, 1024, 0x00000002 }, /* SUB */
{ op_410_0_comp_ff, 1040, 0x00000002 }, /* SUB */
{ op_418_0_comp_ff, 1048, 0x00000002 }, /* SUB */
{ op_420_0_comp_ff, 1056, 0x00000002 }, /* SUB */
{ op_428_0_comp_ff, 1064, 0x00000002 }, /* SUB */
{ op_430_0_comp_ff, 1072, 0x00000002 }, /* SUB */
{ op_438_0_comp_ff, 1080, 0x00000002 }, /* SUB */
{ op_439_0_comp_ff, 1081, 0x00000002 }, /* SUB */
{ op_440_0_comp_ff, 1088, 0x00000002 }, /* SUB */
{ op_450_0_comp_ff, 1104, 0x00000002 }, /* SUB */
{ op_458_0_comp_ff, 1112, 0x00000002 }, /* SUB */
{ op_460_0_comp_ff, 1120, 0x00000002 }, /* SUB */
{ op_468_0_comp_ff, 1128, 0x00000002 }, /* SUB */
{ op_470_0_comp_ff, 1136, 0x00000002 }, /* SUB */
{ op_478_0_comp_ff, 1144, 0x00000002 }, /* SUB */
{ op_479_0_comp_ff, 1145, 0x00000002 }, /* SUB */
{ op_480_0_comp_ff, 1152, 0x00000002 }, /* SUB */
{ op_490_0_comp_ff, 1168, 0x00000002 }, /* SUB */
{ op_498_0_comp_ff, 1176, 0x00000002 }, /* SUB */
{ op_4a0_0_comp_ff, 1184, 0x00000002 }, /* SUB */
{ op_4a8_0_comp_ff, 1192, 0x00000002 }, /* SUB */
{ op_4b0_0_comp_ff, 1200, 0x00000002 }, /* SUB */
{ op_4b8_0_comp_ff, 1208, 0x00000002 }, /* SUB */
{ op_4b9_0_comp_ff, 1209, 0x00000002 }, /* SUB */
#ifdef CPU_AARCH64
{ op_04d0_0_comp_ff, 1232, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1232, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04e8_0_comp_ff, 1256, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1256, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f0_0_comp_ff, 1264, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1264, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f8_0_comp_ff, 1272, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1272, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f9_0_comp_ff, 1273, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1273, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04fa_0_comp_ff, 1274, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1274, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04fb_0_comp_ff, 1275, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1275, 0x00000001 }, /* CHK2 */
#endif
{ op_600_0_comp_ff, 1536, 0x00000002 }, /* ADD */
{ op_610_0_comp_ff, 1552, 0x00000002 }, /* ADD */
{ op_618_0_comp_ff, 1560, 0x00000002 }, /* ADD */
{ op_620_0_comp_ff, 1568, 0x00000002 }, /* ADD */
{ op_628_0_comp_ff, 1576, 0x00000002 }, /* ADD */
{ op_630_0_comp_ff, 1584, 0x00000002 }, /* ADD */
{ op_638_0_comp_ff, 1592, 0x00000002 }, /* ADD */
{ op_639_0_comp_ff, 1593, 0x00000002 }, /* ADD */
{ op_640_0_comp_ff, 1600, 0x00000002 }, /* ADD */
{ op_650_0_comp_ff, 1616, 0x00000002 }, /* ADD */
{ op_658_0_comp_ff, 1624, 0x00000002 }, /* ADD */
{ op_660_0_comp_ff, 1632, 0x00000002 }, /* ADD */
{ op_668_0_comp_ff, 1640, 0x00000002 }, /* ADD */
{ op_670_0_comp_ff, 1648, 0x00000002 }, /* ADD */
{ op_678_0_comp_ff, 1656, 0x00000002 }, /* ADD */
{ op_679_0_comp_ff, 1657, 0x00000002 }, /* ADD */
{ op_680_0_comp_ff, 1664, 0x00000002 }, /* ADD */
{ op_690_0_comp_ff, 1680, 0x00000002 }, /* ADD */
{ op_698_0_comp_ff, 1688, 0x00000002 }, /* ADD */
{ op_6a0_0_comp_ff, 1696, 0x00000002 }, /* ADD */
{ op_6a8_0_comp_ff, 1704, 0x00000002 }, /* ADD */
{ op_6b0_0_comp_ff, 1712, 0x00000002 }, /* ADD */
{ op_6b8_0_comp_ff, 1720, 0x00000002 }, /* ADD */
{ op_6b9_0_comp_ff, 1721, 0x00000002 }, /* ADD */
{ NULL, 1728, 0x00000001 }, /* RTM */
{ NULL, 1736, 0x00000001 }, /* RTM */
{ NULL, 1744, 0x00000001 }, /* CALLM */
{ NULL, 1768, 0x00000001 }, /* CALLM */
{ NULL, 1776, 0x00000001 }, /* CALLM */
{ NULL, 1784, 0x00000001 }, /* CALLM */
{ NULL, 1785, 0x00000001 }, /* CALLM */
{ NULL, 1786, 0x00000001 }, /* CALLM */
{ NULL, 1787, 0x00000001 }, /* CALLM */
{ op_800_0_comp_ff, 2048, 0x00000002 }, /* BTST */
{ op_810_0_comp_ff, 2064, 0x00000002 }, /* BTST */
{ op_818_0_comp_ff, 2072, 0x00000002 }, /* BTST */
{ op_820_0_comp_ff, 2080, 0x00000002 }, /* BTST */
{ op_828_0_comp_ff, 2088, 0x00000002 }, /* BTST */
{ op_830_0_comp_ff, 2096, 0x00000002 }, /* BTST */
{ op_838_0_comp_ff, 2104, 0x00000002 }, /* BTST */
{ op_839_0_comp_ff, 2105, 0x00000002 }, /* BTST */
{ op_83a_0_comp_ff, 2106, 0x00000002 }, /* BTST */
{ op_83b_0_comp_ff, 2107, 0x00000002 }, /* BTST */
{ op_840_0_comp_ff, 2112, 0x00000002 }, /* BCHG */
{ op_850_0_comp_ff, 2128, 0x00000002 }, /* BCHG */
{ op_858_0_comp_ff, 2136, 0x00000002 }, /* BCHG */
{ op_860_0_comp_ff, 2144, 0x00000002 }, /* BCHG */
{ op_868_0_comp_ff, 2152, 0x00000002 }, /* BCHG */
{ op_870_0_comp_ff, 2160, 0x00000002 }, /* BCHG */
{ op_878_0_comp_ff, 2168, 0x00000002 }, /* BCHG */
{ op_879_0_comp_ff, 2169, 0x00000002 }, /* BCHG */
{ op_880_0_comp_ff, 2176, 0x00000002 }, /* BCLR */
{ op_890_0_comp_ff, 2192, 0x00000002 }, /* BCLR */
{ op_898_0_comp_ff, 2200, 0x00000002 }, /* BCLR */
{ op_8a0_0_comp_ff, 2208, 0x00000002 }, /* BCLR */
{ op_8a8_0_comp_ff, 2216, 0x00000002 }, /* BCLR */
{ op_8b0_0_comp_ff, 2224, 0x00000002 }, /* BCLR */
{ op_8b8_0_comp_ff, 2232, 0x00000002 }, /* BCLR */
{ op_8b9_0_comp_ff, 2233, 0x00000002 }, /* BCLR */
{ op_8c0_0_comp_ff, 2240, 0x00000002 }, /* BSET */
{ op_8d0_0_comp_ff, 2256, 0x00000002 }, /* BSET */
{ op_8d8_0_comp_ff, 2264, 0x00000002 }, /* BSET */
{ op_8e0_0_comp_ff, 2272, 0x00000002 }, /* BSET */
{ op_8e8_0_comp_ff, 2280, 0x00000002 }, /* BSET */
{ op_8f0_0_comp_ff, 2288, 0x00000002 }, /* BSET */
{ op_8f8_0_comp_ff, 2296, 0x00000002 }, /* BSET */
{ op_8f9_0_comp_ff, 2297, 0x00000002 }, /* BSET */
{ op_a00_0_comp_ff, 2560, 0x00000002 }, /* EOR */
{ op_a10_0_comp_ff, 2576, 0x00000002 }, /* EOR */
{ op_a18_0_comp_ff, 2584, 0x00000002 }, /* EOR */
{ op_a20_0_comp_ff, 2592, 0x00000002 }, /* EOR */
{ op_a28_0_comp_ff, 2600, 0x00000002 }, /* EOR */
{ op_a30_0_comp_ff, 2608, 0x00000002 }, /* EOR */
{ op_a38_0_comp_ff, 2616, 0x00000002 }, /* EOR */
{ op_a39_0_comp_ff, 2617, 0x00000002 }, /* EOR */
{ op_a3c_0_comp_ff, 2620, 0x00000002 }, /* EORSR */
{ op_a40_0_comp_ff, 2624, 0x00000002 }, /* EOR */
{ op_a50_0_comp_ff, 2640, 0x00000002 }, /* EOR */
{ op_a58_0_comp_ff, 2648, 0x00000002 }, /* EOR */
{ op_a60_0_comp_ff, 2656, 0x00000002 }, /* EOR */
{ op_a68_0_comp_ff, 2664, 0x00000002 }, /* EOR */
{ op_a70_0_comp_ff, 2672, 0x00000002 }, /* EOR */
{ op_a78_0_comp_ff, 2680, 0x00000002 }, /* EOR */
{ op_a79_0_comp_ff, 2681, 0x00000002 }, /* EOR */
{ NULL, 2684, 0x00000002 }, /* EORSR */
{ op_a80_0_comp_ff, 2688, 0x00000002 }, /* EOR */
{ op_a90_0_comp_ff, 2704, 0x00000002 }, /* EOR */
{ op_a98_0_comp_ff, 2712, 0x00000002 }, /* EOR */
{ op_aa0_0_comp_ff, 2720, 0x00000002 }, /* EOR */
{ op_aa8_0_comp_ff, 2728, 0x00000002 }, /* EOR */
{ op_ab0_0_comp_ff, 2736, 0x00000002 }, /* EOR */
{ op_ab8_0_comp_ff, 2744, 0x00000002 }, /* EOR */
{ op_ab9_0_comp_ff, 2745, 0x00000002 }, /* EOR */
#ifdef CPU_AARCH64
{ op_0ad0_0_comp_ff, 2768, 0x00000002 }, /* CAS */
#else
{ NULL, 2768, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ad8_0_comp_ff, 2776, 0x00000002 }, /* CAS */
#else
{ NULL, 2776, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ae0_0_comp_ff, 2784, 0x00000002 }, /* CAS */
#else
{ NULL, 2784, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ae8_0_comp_ff, 2792, 0x00000002 }, /* CAS */
#else
{ NULL, 2792, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af0_0_comp_ff, 2800, 0x00000002 }, /* CAS */
#else
{ NULL, 2800, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af8_0_comp_ff, 2808, 0x00000002 }, /* CAS */
#else
{ NULL, 2808, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af9_0_comp_ff, 2809, 0x00000002 }, /* CAS */
#else
{ NULL, 2809, 0x00000000 }, /* CAS */
#endif
{ op_c00_0_comp_ff, 3072, 0x00000002 }, /* CMP */
{ op_c10_0_comp_ff, 3088, 0x00000002 }, /* CMP */
{ op_c18_0_comp_ff, 3096, 0x00000002 }, /* CMP */
{ op_c20_0_comp_ff, 3104, 0x00000002 }, /* CMP */
{ op_c28_0_comp_ff, 3112, 0x00000002 }, /* CMP */
{ op_c30_0_comp_ff, 3120, 0x00000002 }, /* CMP */
{ op_c38_0_comp_ff, 3128, 0x00000002 }, /* CMP */
{ op_c39_0_comp_ff, 3129, 0x00000002 }, /* CMP */
{ op_c3a_0_comp_ff, 3130, 0x00000002 }, /* CMP */
{ op_c3b_0_comp_ff, 3131, 0x00000002 }, /* CMP */
{ op_c40_0_comp_ff, 3136, 0x00000002 }, /* CMP */
{ op_c50_0_comp_ff, 3152, 0x00000002 }, /* CMP */
{ op_c58_0_comp_ff, 3160, 0x00000002 }, /* CMP */
{ op_c60_0_comp_ff, 3168, 0x00000002 }, /* CMP */
{ op_c68_0_comp_ff, 3176, 0x00000002 }, /* CMP */
{ op_c70_0_comp_ff, 3184, 0x00000002 }, /* CMP */
{ op_c78_0_comp_ff, 3192, 0x00000002 }, /* CMP */
{ op_c79_0_comp_ff, 3193, 0x00000002 }, /* CMP */
{ op_c7a_0_comp_ff, 3194, 0x00000002 }, /* CMP */
{ op_c7b_0_comp_ff, 3195, 0x00000002 }, /* CMP */
{ op_c80_0_comp_ff, 3200, 0x00000002 }, /* CMP */
{ op_c90_0_comp_ff, 3216, 0x00000002 }, /* CMP */
{ op_c98_0_comp_ff, 3224, 0x00000002 }, /* CMP */
{ op_ca0_0_comp_ff, 3232, 0x00000002 }, /* CMP */
{ op_ca8_0_comp_ff, 3240, 0x00000002 }, /* CMP */
{ op_cb0_0_comp_ff, 3248, 0x00000002 }, /* CMP */
{ op_cb8_0_comp_ff, 3256, 0x00000002 }, /* CMP */
{ op_cb9_0_comp_ff, 3257, 0x00000002 }, /* CMP */
{ op_cba_0_comp_ff, 3258, 0x00000002 }, /* CMP */
{ op_cbb_0_comp_ff, 3259, 0x00000002 }, /* CMP */
#ifdef CPU_AARCH64
{ op_0cd0_0_comp_ff, 3280, 0x00000002 }, /* CAS */
#else
{ NULL, 3280, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cd8_0_comp_ff, 3288, 0x00000002 }, /* CAS */
#else
{ NULL, 3288, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ce0_0_comp_ff, 3296, 0x00000002 }, /* CAS */
#else
{ NULL, 3296, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ce8_0_comp_ff, 3304, 0x00000002 }, /* CAS */
#else
{ NULL, 3304, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf0_0_comp_ff, 3312, 0x00000002 }, /* CAS */
#else
{ NULL, 3312, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf8_0_comp_ff, 3320, 0x00000002 }, /* CAS */
#else
{ NULL, 3320, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf9_0_comp_ff, 3321, 0x00000002 }, /* CAS */
#else
{ NULL, 3321, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cfc_0_comp_ff, 3324, 0x00000002 }, /* CAS2 */
#else
{ NULL, 3324, 0x00000000 }, /* CAS2 */
#endif
{ NULL, 3600, 0x00000001 }, /* MOVES */
{ NULL, 3608, 0x00000001 }, /* MOVES */
{ NULL, 3616, 0x00000001 }, /* MOVES */
{ NULL, 3624, 0x00000001 }, /* MOVES */
{ NULL, 3632, 0x00000001 }, /* MOVES */
{ NULL, 3640, 0x00000001 }, /* MOVES */
{ NULL, 3641, 0x00000001 }, /* MOVES */
{ NULL, 3664, 0x00000001 }, /* MOVES */
{ NULL, 3672, 0x00000001 }, /* MOVES */
{ NULL, 3680, 0x00000001 }, /* MOVES */
{ NULL, 3688, 0x00000001 }, /* MOVES */
{ NULL, 3696, 0x00000001 }, /* MOVES */
{ NULL, 3704, 0x00000001 }, /* MOVES */
{ NULL, 3705, 0x00000001 }, /* MOVES */
{ NULL, 3728, 0x00000001 }, /* MOVES */
{ NULL, 3736, 0x00000001 }, /* MOVES */
{ NULL, 3744, 0x00000001 }, /* MOVES */
{ NULL, 3752, 0x00000001 }, /* MOVES */
{ NULL, 3760, 0x00000001 }, /* MOVES */
{ NULL, 3768, 0x00000001 }, /* MOVES */
{ NULL, 3769, 0x00000001 }, /* MOVES */
#ifdef CPU_AARCH64
{ op_0ed0_0_comp_ff, 3792, 0x00000002 }, /* CAS */
#else
{ NULL, 3792, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ed8_0_comp_ff, 3800, 0x00000002 }, /* CAS */
#else
{ NULL, 3800, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ee0_0_comp_ff, 3808, 0x00000002 }, /* CAS */
#else
{ NULL, 3808, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ee8_0_comp_ff, 3816, 0x00000002 }, /* CAS */
#else
{ NULL, 3816, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef0_0_comp_ff, 3824, 0x00000002 }, /* CAS */
#else
{ NULL, 3824, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef8_0_comp_ff, 3832, 0x00000002 }, /* CAS */
#else
{ NULL, 3832, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef9_0_comp_ff, 3833, 0x00000002 }, /* CAS */
#else
{ NULL, 3833, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0efc_0_comp_ff, 3836, 0x00000002 }, /* CAS2 */
#else
{ NULL, 3836, 0x00000000 }, /* CAS2 */
#endif
{ op_1000_0_comp_ff, 4096, 0x00000000 }, /* MOVE */
{ op_1010_0_comp_ff, 4112, 0x00000000 }, /* MOVE */
{ op_1018_0_comp_ff, 4120, 0x00000000 }, /* MOVE */
{ op_1020_0_comp_ff, 4128, 0x00000000 }, /* MOVE */
{ op_1028_0_comp_ff, 4136, 0x00000002 }, /* MOVE */
{ op_1030_0_comp_ff, 4144, 0x00000002 }, /* MOVE */
{ op_1038_0_comp_ff, 4152, 0x00000002 }, /* MOVE */
{ op_1039_0_comp_ff, 4153, 0x00000002 }, /* MOVE */
{ op_103a_0_comp_ff, 4154, 0x00000002 }, /* MOVE */
{ op_103b_0_comp_ff, 4155, 0x00000002 }, /* MOVE */
{ op_103c_0_comp_ff, 4156, 0x00000002 }, /* MOVE */
{ op_1080_0_comp_ff, 4224, 0x00000000 }, /* MOVE */
{ op_1090_0_comp_ff, 4240, 0x00000000 }, /* MOVE */
{ op_1098_0_comp_ff, 4248, 0x00000000 }, /* MOVE */
{ op_10a0_0_comp_ff, 4256, 0x00000000 }, /* MOVE */
{ op_10a8_0_comp_ff, 4264, 0x00000002 }, /* MOVE */
{ op_10b0_0_comp_ff, 4272, 0x00000002 }, /* MOVE */
{ op_10b8_0_comp_ff, 4280, 0x00000002 }, /* MOVE */
{ op_10b9_0_comp_ff, 4281, 0x00000002 }, /* MOVE */
{ op_10ba_0_comp_ff, 4282, 0x00000002 }, /* MOVE */
{ op_10bb_0_comp_ff, 4283, 0x00000002 }, /* MOVE */
{ op_10bc_0_comp_ff, 4284, 0x00000002 }, /* MOVE */
{ op_10c0_0_comp_ff, 4288, 0x00000000 }, /* MOVE */
{ op_10d0_0_comp_ff, 4304, 0x00000000 }, /* MOVE */
{ op_10d8_0_comp_ff, 4312, 0x00000000 }, /* MOVE */
{ op_10e0_0_comp_ff, 4320, 0x00000000 }, /* MOVE */
{ op_10e8_0_comp_ff, 4328, 0x00000002 }, /* MOVE */
{ op_10f0_0_comp_ff, 4336, 0x00000002 }, /* MOVE */
{ op_10f8_0_comp_ff, 4344, 0x00000002 }, /* MOVE */
{ op_10f9_0_comp_ff, 4345, 0x00000002 }, /* MOVE */
{ op_10fa_0_comp_ff, 4346, 0x00000002 }, /* MOVE */
{ op_10fb_0_comp_ff, 4347, 0x00000002 }, /* MOVE */
{ op_10fc_0_comp_ff, 4348, 0x00000002 }, /* MOVE */
{ op_1100_0_comp_ff, 4352, 0x00000000 }, /* MOVE */
{ op_1110_0_comp_ff, 4368, 0x00000000 }, /* MOVE */
{ op_1118_0_comp_ff, 4376, 0x00000000 }, /* MOVE */
{ op_1120_0_comp_ff, 4384, 0x00000000 }, /* MOVE */
{ op_1128_0_comp_ff, 4392, 0x00000002 }, /* MOVE */
{ op_1130_0_comp_ff, 4400, 0x00000002 }, /* MOVE */
{ op_1138_0_comp_ff, 4408, 0x00000002 }, /* MOVE */
{ op_1139_0_comp_ff, 4409, 0x00000002 }, /* MOVE */
{ op_113a_0_comp_ff, 4410, 0x00000002 }, /* MOVE */
{ op_113b_0_comp_ff, 4411, 0x00000002 }, /* MOVE */
{ op_113c_0_comp_ff, 4412, 0x00000002 }, /* MOVE */
{ op_1140_0_comp_ff, 4416, 0x00000002 }, /* MOVE */
{ op_1150_0_comp_ff, 4432, 0x00000002 }, /* MOVE */
{ op_1158_0_comp_ff, 4440, 0x00000002 }, /* MOVE */
{ op_1160_0_comp_ff, 4448, 0x00000002 }, /* MOVE */
{ op_1168_0_comp_ff, 4456, 0x00000002 }, /* MOVE */
{ op_1170_0_comp_ff, 4464, 0x00000002 }, /* MOVE */
{ op_1178_0_comp_ff, 4472, 0x00000002 }, /* MOVE */
{ op_1179_0_comp_ff, 4473, 0x00000002 }, /* MOVE */
{ op_117a_0_comp_ff, 4474, 0x00000002 }, /* MOVE */
{ op_117b_0_comp_ff, 4475, 0x00000002 }, /* MOVE */
{ op_117c_0_comp_ff, 4476, 0x00000002 }, /* MOVE */
{ op_1180_0_comp_ff, 4480, 0x00000002 }, /* MOVE */
{ op_1190_0_comp_ff, 4496, 0x00000002 }, /* MOVE */
{ op_1198_0_comp_ff, 4504, 0x00000002 }, /* MOVE */
{ op_11a0_0_comp_ff, 4512, 0x00000002 }, /* MOVE */
{ op_11a8_0_comp_ff, 4520, 0x00000002 }, /* MOVE */
{ op_11b0_0_comp_ff, 4528, 0x00000002 }, /* MOVE */
{ op_11b8_0_comp_ff, 4536, 0x00000002 }, /* MOVE */
{ op_11b9_0_comp_ff, 4537, 0x00000002 }, /* MOVE */
{ op_11ba_0_comp_ff, 4538, 0x00000002 }, /* MOVE */
{ op_11bb_0_comp_ff, 4539, 0x00000002 }, /* MOVE */
{ op_11bc_0_comp_ff, 4540, 0x00000002 }, /* MOVE */
{ op_11c0_0_comp_ff, 4544, 0x00000002 }, /* MOVE */
{ op_11d0_0_comp_ff, 4560, 0x00000002 }, /* MOVE */
{ op_11d8_0_comp_ff, 4568, 0x00000002 }, /* MOVE */
{ op_11e0_0_comp_ff, 4576, 0x00000002 }, /* MOVE */
{ op_11e8_0_comp_ff, 4584, 0x00000002 }, /* MOVE */
{ op_11f0_0_comp_ff, 4592, 0x00000002 }, /* MOVE */
{ op_11f8_0_comp_ff, 4600, 0x00000002 }, /* MOVE */
{ op_11f9_0_comp_ff, 4601, 0x00000002 }, /* MOVE */
{ op_11fa_0_comp_ff, 4602, 0x00000002 }, /* MOVE */
{ op_11fb_0_comp_ff, 4603, 0x00000002 }, /* MOVE */
{ op_11fc_0_comp_ff, 4604, 0x00000002 }, /* MOVE */
{ op_13c0_0_comp_ff, 5056, 0x00000002 }, /* MOVE */
{ op_13d0_0_comp_ff, 5072, 0x00000002 }, /* MOVE */
{ op_13d8_0_comp_ff, 5080, 0x00000002 }, /* MOVE */
{ op_13e0_0_comp_ff, 5088, 0x00000002 }, /* MOVE */
{ op_13e8_0_comp_ff, 5096, 0x00000002 }, /* MOVE */
{ op_13f0_0_comp_ff, 5104, 0x00000002 }, /* MOVE */
{ op_13f8_0_comp_ff, 5112, 0x00000002 }, /* MOVE */
{ op_13f9_0_comp_ff, 5113, 0x00000002 }, /* MOVE */
{ op_13fa_0_comp_ff, 5114, 0x00000002 }, /* MOVE */
{ op_13fb_0_comp_ff, 5115, 0x00000002 }, /* MOVE */
{ op_13fc_0_comp_ff, 5116, 0x00000002 }, /* MOVE */
{ op_2000_0_comp_ff, 8192, 0x00000000 }, /* MOVE */
{ op_2008_0_comp_ff, 8200, 0x00000000 }, /* MOVE */
{ op_2010_0_comp_ff, 8208, 0x00000000 }, /* MOVE */
{ op_2018_0_comp_ff, 8216, 0x00000000 }, /* MOVE */
{ op_2020_0_comp_ff, 8224, 0x00000000 }, /* MOVE */
{ op_2028_0_comp_ff, 8232, 0x00000002 }, /* MOVE */
{ op_2030_0_comp_ff, 8240, 0x00000002 }, /* MOVE */
{ op_2038_0_comp_ff, 8248, 0x00000002 }, /* MOVE */
{ op_2039_0_comp_ff, 8249, 0x00000002 }, /* MOVE */
{ op_203a_0_comp_ff, 8250, 0x00000002 }, /* MOVE */
{ op_203b_0_comp_ff, 8251, 0x00000002 }, /* MOVE */
{ op_203c_0_comp_ff, 8252, 0x00000002 }, /* MOVE */
{ op_2040_0_comp_ff, 8256, 0x00000000 }, /* MOVEA */
{ op_2048_0_comp_ff, 8264, 0x00000000 }, /* MOVEA */
{ op_2050_0_comp_ff, 8272, 0x00000000 }, /* MOVEA */
{ op_2058_0_comp_ff, 8280, 0x00000000 }, /* MOVEA */
{ op_2060_0_comp_ff, 8288, 0x00000000 }, /* MOVEA */
{ op_2068_0_comp_ff, 8296, 0x00000002 }, /* MOVEA */
{ op_2070_0_comp_ff, 8304, 0x00000002 }, /* MOVEA */
{ op_2078_0_comp_ff, 8312, 0x00000002 }, /* MOVEA */
{ op_2079_0_comp_ff, 8313, 0x00000002 }, /* MOVEA */
{ op_207a_0_comp_ff, 8314, 0x00000002 }, /* MOVEA */
{ op_207b_0_comp_ff, 8315, 0x00000002 }, /* MOVEA */
{ op_207c_0_comp_ff, 8316, 0x00000002 }, /* MOVEA */
{ op_2080_0_comp_ff, 8320, 0x00000000 }, /* MOVE */
{ op_2088_0_comp_ff, 8328, 0x00000000 }, /* MOVE */
{ op_2090_0_comp_ff, 8336, 0x00000000 }, /* MOVE */
{ op_2098_0_comp_ff, 8344, 0x00000000 }, /* MOVE */
{ op_20a0_0_comp_ff, 8352, 0x00000000 }, /* MOVE */
{ op_20a8_0_comp_ff, 8360, 0x00000002 }, /* MOVE */
{ op_20b0_0_comp_ff, 8368, 0x00000002 }, /* MOVE */
{ op_20b8_0_comp_ff, 8376, 0x00000002 }, /* MOVE */
{ op_20b9_0_comp_ff, 8377, 0x00000002 }, /* MOVE */
{ op_20ba_0_comp_ff, 8378, 0x00000002 }, /* MOVE */
{ op_20bb_0_comp_ff, 8379, 0x00000002 }, /* MOVE */
{ op_20bc_0_comp_ff, 8380, 0x00000002 }, /* MOVE */
{ op_20c0_0_comp_ff, 8384, 0x00000000 }, /* MOVE */
{ op_20c8_0_comp_ff, 8392, 0x00000000 }, /* MOVE */
{ op_20d0_0_comp_ff, 8400, 0x00000000 }, /* MOVE */
{ op_20d8_0_comp_ff, 8408, 0x00000000 }, /* MOVE */
{ op_20e0_0_comp_ff, 8416, 0x00000000 }, /* MOVE */
{ op_20e8_0_comp_ff, 8424, 0x00000002 }, /* MOVE */
{ op_20f0_0_comp_ff, 8432, 0x00000002 }, /* MOVE */
{ op_20f8_0_comp_ff, 8440, 0x00000002 }, /* MOVE */
{ op_20f9_0_comp_ff, 8441, 0x00000002 }, /* MOVE */
{ op_20fa_0_comp_ff, 8442, 0x00000002 }, /* MOVE */
{ op_20fb_0_comp_ff, 8443, 0x00000002 }, /* MOVE */
{ op_20fc_0_comp_ff, 8444, 0x00000002 }, /* MOVE */
{ op_2100_0_comp_ff, 8448, 0x00000000 }, /* MOVE */
{ op_2108_0_comp_ff, 8456, 0x00000000 }, /* MOVE */
{ op_2110_0_comp_ff, 8464, 0x00000000 }, /* MOVE */
{ op_2118_0_comp_ff, 8472, 0x00000000 }, /* MOVE */
{ op_2120_0_comp_ff, 8480, 0x00000000 }, /* MOVE */
{ op_2128_0_comp_ff, 8488, 0x00000002 }, /* MOVE */
{ op_2130_0_comp_ff, 8496, 0x00000002 }, /* MOVE */
{ op_2138_0_comp_ff, 8504, 0x00000002 }, /* MOVE */
{ op_2139_0_comp_ff, 8505, 0x00000002 }, /* MOVE */
{ op_213a_0_comp_ff, 8506, 0x00000002 }, /* MOVE */
{ op_213b_0_comp_ff, 8507, 0x00000002 }, /* MOVE */
{ op_213c_0_comp_ff, 8508, 0x00000002 }, /* MOVE */
{ op_2140_0_comp_ff, 8512, 0x00000002 }, /* MOVE */
{ op_2148_0_comp_ff, 8520, 0x00000002 }, /* MOVE */
{ op_2150_0_comp_ff, 8528, 0x00000002 }, /* MOVE */
{ op_2158_0_comp_ff, 8536, 0x00000002 }, /* MOVE */
{ op_2160_0_comp_ff, 8544, 0x00000002 }, /* MOVE */
{ op_2168_0_comp_ff, 8552, 0x00000002 }, /* MOVE */
{ op_2170_0_comp_ff, 8560, 0x00000002 }, /* MOVE */
{ op_2178_0_comp_ff, 8568, 0x00000002 }, /* MOVE */
{ op_2179_0_comp_ff, 8569, 0x00000002 }, /* MOVE */
{ op_217a_0_comp_ff, 8570, 0x00000002 }, /* MOVE */
{ op_217b_0_comp_ff, 8571, 0x00000002 }, /* MOVE */
{ op_217c_0_comp_ff, 8572, 0x00000002 }, /* MOVE */
{ op_2180_0_comp_ff, 8576, 0x00000002 }, /* MOVE */
{ op_2188_0_comp_ff, 8584, 0x00000002 }, /* MOVE */
{ op_2190_0_comp_ff, 8592, 0x00000002 }, /* MOVE */
{ op_2198_0_comp_ff, 8600, 0x00000002 }, /* MOVE */
{ op_21a0_0_comp_ff, 8608, 0x00000002 }, /* MOVE */
{ op_21a8_0_comp_ff, 8616, 0x00000002 }, /* MOVE */
{ op_21b0_0_comp_ff, 8624, 0x00000002 }, /* MOVE */
{ op_21b8_0_comp_ff, 8632, 0x00000002 }, /* MOVE */
{ op_21b9_0_comp_ff, 8633, 0x00000002 }, /* MOVE */
{ op_21ba_0_comp_ff, 8634, 0x00000002 }, /* MOVE */
{ op_21bb_0_comp_ff, 8635, 0x00000002 }, /* MOVE */
{ op_21bc_0_comp_ff, 8636, 0x00000002 }, /* MOVE */
{ op_21c0_0_comp_ff, 8640, 0x00000002 }, /* MOVE */
{ op_21c8_0_comp_ff, 8648, 0x00000002 }, /* MOVE */
{ op_21d0_0_comp_ff, 8656, 0x00000002 }, /* MOVE */
{ op_21d8_0_comp_ff, 8664, 0x00000002 }, /* MOVE */
{ op_21e0_0_comp_ff, 8672, 0x00000002 }, /* MOVE */
{ op_21e8_0_comp_ff, 8680, 0x00000002 }, /* MOVE */
{ op_21f0_0_comp_ff, 8688, 0x00000002 }, /* MOVE */
{ op_21f8_0_comp_ff, 8696, 0x00000002 }, /* MOVE */
{ op_21f9_0_comp_ff, 8697, 0x00000002 }, /* MOVE */
{ op_21fa_0_comp_ff, 8698, 0x00000002 }, /* MOVE */
{ op_21fb_0_comp_ff, 8699, 0x00000002 }, /* MOVE */
{ op_21fc_0_comp_ff, 8700, 0x00000002 }, /* MOVE */
{ op_23c0_0_comp_ff, 9152, 0x00000002 }, /* MOVE */
{ op_23c8_0_comp_ff, 9160, 0x00000002 }, /* MOVE */
{ op_23d0_0_comp_ff, 9168, 0x00000002 }, /* MOVE */
{ op_23d8_0_comp_ff, 9176, 0x00000002 }, /* MOVE */
{ op_23e0_0_comp_ff, 9184, 0x00000002 }, /* MOVE */
{ op_23e8_0_comp_ff, 9192, 0x00000002 }, /* MOVE */
{ op_23f0_0_comp_ff, 9200, 0x00000002 }, /* MOVE */
{ op_23f8_0_comp_ff, 9208, 0x00000002 }, /* MOVE */
{ op_23f9_0_comp_ff, 9209, 0x00000002 }, /* MOVE */
{ op_23fa_0_comp_ff, 9210, 0x00000002 }, /* MOVE */
{ op_23fb_0_comp_ff, 9211, 0x00000002 }, /* MOVE */
{ op_23fc_0_comp_ff, 9212, 0x00000002 }, /* MOVE */
{ op_3000_0_comp_ff, 12288, 0x00000000 }, /* MOVE */
{ op_3008_0_comp_ff, 12296, 0x00000000 }, /* MOVE */
{ op_3010_0_comp_ff, 12304, 0x00000000 }, /* MOVE */
{ op_3018_0_comp_ff, 12312, 0x00000000 }, /* MOVE */
{ op_3020_0_comp_ff, 12320, 0x00000000 }, /* MOVE */
{ op_3028_0_comp_ff, 12328, 0x00000002 }, /* MOVE */
{ op_3030_0_comp_ff, 12336, 0x00000002 }, /* MOVE */
{ op_3038_0_comp_ff, 12344, 0x00000002 }, /* MOVE */
{ op_3039_0_comp_ff, 12345, 0x00000002 }, /* MOVE */
{ op_303a_0_comp_ff, 12346, 0x00000002 }, /* MOVE */
{ op_303b_0_comp_ff, 12347, 0x00000002 }, /* MOVE */
{ op_303c_0_comp_ff, 12348, 0x00000002 }, /* MOVE */
{ op_3040_0_comp_ff, 12352, 0x00000000 }, /* MOVEA */
{ op_3048_0_comp_ff, 12360, 0x00000000 }, /* MOVEA */
{ op_3050_0_comp_ff, 12368, 0x00000000 }, /* MOVEA */
{ op_3058_0_comp_ff, 12376, 0x00000000 }, /* MOVEA */
{ op_3060_0_comp_ff, 12384, 0x00000000 }, /* MOVEA */
{ op_3068_0_comp_ff, 12392, 0x00000002 }, /* MOVEA */
{ op_3070_0_comp_ff, 12400, 0x00000002 }, /* MOVEA */
{ op_3078_0_comp_ff, 12408, 0x00000002 }, /* MOVEA */
{ op_3079_0_comp_ff, 12409, 0x00000002 }, /* MOVEA */
{ op_307a_0_comp_ff, 12410, 0x00000002 }, /* MOVEA */
{ op_307b_0_comp_ff, 12411, 0x00000002 }, /* MOVEA */
{ op_307c_0_comp_ff, 12412, 0x00000002 }, /* MOVEA */
{ op_3080_0_comp_ff, 12416, 0x00000000 }, /* MOVE */
{ op_3088_0_comp_ff, 12424, 0x00000000 }, /* MOVE */
{ op_3090_0_comp_ff, 12432, 0x00000000 }, /* MOVE */
{ op_3098_0_comp_ff, 12440, 0x00000000 }, /* MOVE */
{ op_30a0_0_comp_ff, 12448, 0x00000000 }, /* MOVE */
{ op_30a8_0_comp_ff, 12456, 0x00000002 }, /* MOVE */
{ op_30b0_0_comp_ff, 12464, 0x00000002 }, /* MOVE */
{ op_30b8_0_comp_ff, 12472, 0x00000002 }, /* MOVE */
{ op_30b9_0_comp_ff, 12473, 0x00000002 }, /* MOVE */
{ op_30ba_0_comp_ff, 12474, 0x00000002 }, /* MOVE */
{ op_30bb_0_comp_ff, 12475, 0x00000002 }, /* MOVE */
{ op_30bc_0_comp_ff, 12476, 0x00000002 }, /* MOVE */
{ op_30c0_0_comp_ff, 12480, 0x00000000 }, /* MOVE */
{ op_30c8_0_comp_ff, 12488, 0x00000000 }, /* MOVE */
{ op_30d0_0_comp_ff, 12496, 0x00000000 }, /* MOVE */
{ op_30d8_0_comp_ff, 12504, 0x00000000 }, /* MOVE */
{ op_30e0_0_comp_ff, 12512, 0x00000000 }, /* MOVE */
{ op_30e8_0_comp_ff, 12520, 0x00000002 }, /* MOVE */
{ op_30f0_0_comp_ff, 12528, 0x00000002 }, /* MOVE */
{ op_30f8_0_comp_ff, 12536, 0x00000002 }, /* MOVE */
{ op_30f9_0_comp_ff, 12537, 0x00000002 }, /* MOVE */
{ op_30fa_0_comp_ff, 12538, 0x00000002 }, /* MOVE */
{ op_30fb_0_comp_ff, 12539, 0x00000002 }, /* MOVE */
{ op_30fc_0_comp_ff, 12540, 0x00000002 }, /* MOVE */
{ op_3100_0_comp_ff, 12544, 0x00000000 }, /* MOVE */
{ op_3108_0_comp_ff, 12552, 0x00000000 }, /* MOVE */
{ op_3110_0_comp_ff, 12560, 0x00000000 }, /* MOVE */
{ op_3118_0_comp_ff, 12568, 0x00000000 }, /* MOVE */
{ op_3120_0_comp_ff, 12576, 0x00000000 }, /* MOVE */
{ op_3128_0_comp_ff, 12584, 0x00000002 }, /* MOVE */
{ op_3130_0_comp_ff, 12592, 0x00000002 }, /* MOVE */
{ op_3138_0_comp_ff, 12600, 0x00000002 }, /* MOVE */
{ op_3139_0_comp_ff, 12601, 0x00000002 }, /* MOVE */
{ op_313a_0_comp_ff, 12602, 0x00000002 }, /* MOVE */
{ op_313b_0_comp_ff, 12603, 0x00000002 }, /* MOVE */
{ op_313c_0_comp_ff, 12604, 0x00000002 }, /* MOVE */
{ op_3140_0_comp_ff, 12608, 0x00000002 }, /* MOVE */
{ op_3148_0_comp_ff, 12616, 0x00000002 }, /* MOVE */
{ op_3150_0_comp_ff, 12624, 0x00000002 }, /* MOVE */
{ op_3158_0_comp_ff, 12632, 0x00000002 }, /* MOVE */
{ op_3160_0_comp_ff, 12640, 0x00000002 }, /* MOVE */
{ op_3168_0_comp_ff, 12648, 0x00000002 }, /* MOVE */
{ op_3170_0_comp_ff, 12656, 0x00000002 }, /* MOVE */
{ op_3178_0_comp_ff, 12664, 0x00000002 }, /* MOVE */
{ op_3179_0_comp_ff, 12665, 0x00000002 }, /* MOVE */
{ op_317a_0_comp_ff, 12666, 0x00000002 }, /* MOVE */
{ op_317b_0_comp_ff, 12667, 0x00000002 }, /* MOVE */
{ op_317c_0_comp_ff, 12668, 0x00000002 }, /* MOVE */
{ op_3180_0_comp_ff, 12672, 0x00000002 }, /* MOVE */
{ op_3188_0_comp_ff, 12680, 0x00000002 }, /* MOVE */
{ op_3190_0_comp_ff, 12688, 0x00000002 }, /* MOVE */
{ op_3198_0_comp_ff, 12696, 0x00000002 }, /* MOVE */
{ op_31a0_0_comp_ff, 12704, 0x00000002 }, /* MOVE */
{ op_31a8_0_comp_ff, 12712, 0x00000002 }, /* MOVE */
{ op_31b0_0_comp_ff, 12720, 0x00000002 }, /* MOVE */
{ op_31b8_0_comp_ff, 12728, 0x00000002 }, /* MOVE */
{ op_31b9_0_comp_ff, 12729, 0x00000002 }, /* MOVE */
{ op_31ba_0_comp_ff, 12730, 0x00000002 }, /* MOVE */
{ op_31bb_0_comp_ff, 12731, 0x00000002 }, /* MOVE */
{ op_31bc_0_comp_ff, 12732, 0x00000002 }, /* MOVE */
{ op_31c0_0_comp_ff, 12736, 0x00000002 }, /* MOVE */
{ op_31c8_0_comp_ff, 12744, 0x00000002 }, /* MOVE */
{ op_31d0_0_comp_ff, 12752, 0x00000002 }, /* MOVE */
{ op_31d8_0_comp_ff, 12760, 0x00000002 }, /* MOVE */
{ op_31e0_0_comp_ff, 12768, 0x00000002 }, /* MOVE */
{ op_31e8_0_comp_ff, 12776, 0x00000002 }, /* MOVE */
{ op_31f0_0_comp_ff, 12784, 0x00000002 }, /* MOVE */
{ op_31f8_0_comp_ff, 12792, 0x00000002 }, /* MOVE */
{ op_31f9_0_comp_ff, 12793, 0x00000002 }, /* MOVE */
{ op_31fa_0_comp_ff, 12794, 0x00000002 }, /* MOVE */
{ op_31fb_0_comp_ff, 12795, 0x00000002 }, /* MOVE */
{ op_31fc_0_comp_ff, 12796, 0x00000002 }, /* MOVE */
{ op_33c0_0_comp_ff, 13248, 0x00000002 }, /* MOVE */
{ op_33c8_0_comp_ff, 13256, 0x00000002 }, /* MOVE */
{ op_33d0_0_comp_ff, 13264, 0x00000002 }, /* MOVE */
{ op_33d8_0_comp_ff, 13272, 0x00000002 }, /* MOVE */
{ op_33e0_0_comp_ff, 13280, 0x00000002 }, /* MOVE */
{ op_33e8_0_comp_ff, 13288, 0x00000002 }, /* MOVE */
{ op_33f0_0_comp_ff, 13296, 0x00000002 }, /* MOVE */
{ op_33f8_0_comp_ff, 13304, 0x00000002 }, /* MOVE */
{ op_33f9_0_comp_ff, 13305, 0x00000002 }, /* MOVE */
{ op_33fa_0_comp_ff, 13306, 0x00000002 }, /* MOVE */
{ op_33fb_0_comp_ff, 13307, 0x00000002 }, /* MOVE */
{ op_33fc_0_comp_ff, 13308, 0x00000002 }, /* MOVE */
{ op_4000_0_comp_ff, 16384, 0x00000008 }, /* NEGX */
{ op_4010_0_comp_ff, 16400, 0x00000008 }, /* NEGX */
{ op_4018_0_comp_ff, 16408, 0x00000008 }, /* NEGX */
{ op_4020_0_comp_ff, 16416, 0x00000008 }, /* NEGX */
{ op_4028_0_comp_ff, 16424, 0x0000000a }, /* NEGX */
{ op_4030_0_comp_ff, 16432, 0x0000000a }, /* NEGX */
{ op_4038_0_comp_ff, 16440, 0x0000000a }, /* NEGX */
{ op_4039_0_comp_ff, 16441, 0x0000000a }, /* NEGX */
{ op_4040_0_comp_ff, 16448, 0x00000008 }, /* NEGX */
{ op_4050_0_comp_ff, 16464, 0x00000008 }, /* NEGX */
{ op_4058_0_comp_ff, 16472, 0x00000008 }, /* NEGX */
{ op_4060_0_comp_ff, 16480, 0x00000008 }, /* NEGX */
{ op_4068_0_comp_ff, 16488, 0x0000000a }, /* NEGX */
{ op_4070_0_comp_ff, 16496, 0x0000000a }, /* NEGX */
{ op_4078_0_comp_ff, 16504, 0x0000000a }, /* NEGX */
{ op_4079_0_comp_ff, 16505, 0x0000000a }, /* NEGX */
{ op_4080_0_comp_ff, 16512, 0x00000008 }, /* NEGX */
{ op_4090_0_comp_ff, 16528, 0x00000008 }, /* NEGX */
{ op_4098_0_comp_ff, 16536, 0x00000008 }, /* NEGX */
{ op_40a0_0_comp_ff, 16544, 0x00000008 }, /* NEGX */
{ op_40a8_0_comp_ff, 16552, 0x0000000a }, /* NEGX */
{ op_40b0_0_comp_ff, 16560, 0x0000000a }, /* NEGX */
{ op_40b8_0_comp_ff, 16568, 0x0000000a }, /* NEGX */
{ op_40b9_0_comp_ff, 16569, 0x0000000a }, /* NEGX */
{ NULL, 16576, 0x00000001 }, /* MVSR2 */
{ NULL, 16592, 0x00000001 }, /* MVSR2 */
{ NULL, 16600, 0x00000001 }, /* MVSR2 */
{ NULL, 16608, 0x00000001 }, /* MVSR2 */
{ NULL, 16616, 0x00000001 }, /* MVSR2 */
{ NULL, 16624, 0x00000001 }, /* MVSR2 */
{ NULL, 16632, 0x00000001 }, /* MVSR2 */
{ NULL, 16633, 0x00000001 }, /* MVSR2 */
{ NULL, 16640, 0x00000001 }, /* CHK */
{ NULL, 16656, 0x00000001 }, /* CHK */
{ NULL, 16664, 0x00000001 }, /* CHK */
{ NULL, 16672, 0x00000001 }, /* CHK */
{ NULL, 16680, 0x00000001 }, /* CHK */
{ NULL, 16688, 0x00000001 }, /* CHK */
{ NULL, 16696, 0x00000001 }, /* CHK */
{ NULL, 16697, 0x00000001 }, /* CHK */
{ NULL, 16698, 0x00000001 }, /* CHK */
{ NULL, 16699, 0x00000001 }, /* CHK */
{ NULL, 16700, 0x00000001 }, /* CHK */
{ NULL, 16768, 0x00000001 }, /* CHK */
{ NULL, 16784, 0x00000001 }, /* CHK */
{ NULL, 16792, 0x00000001 }, /* CHK */
{ NULL, 16800, 0x00000001 }, /* CHK */
{ NULL, 16808, 0x00000001 }, /* CHK */
{ NULL, 16816, 0x00000001 }, /* CHK */
{ NULL, 16824, 0x00000001 }, /* CHK */
{ NULL, 16825, 0x00000001 }, /* CHK */
{ NULL, 16826, 0x00000001 }, /* CHK */
{ NULL, 16827, 0x00000001 }, /* CHK */
{ NULL, 16828, 0x00000001 }, /* CHK */
{ op_41d0_0_comp_ff, 16848, 0x00000000 }, /* LEA */
{ op_41e8_0_comp_ff, 16872, 0x00000002 }, /* LEA */
{ op_41f0_0_comp_ff, 16880, 0x00000002 }, /* LEA */
{ op_41f8_0_comp_ff, 16888, 0x00000002 }, /* LEA */
{ op_41f9_0_comp_ff, 16889, 0x00000002 }, /* LEA */
{ op_41fa_0_comp_ff, 16890, 0x00000002 }, /* LEA */
{ op_41fb_0_comp_ff, 16891, 0x00000002 }, /* LEA */
{ op_4200_0_comp_ff, 16896, 0x00000000 }, /* CLR */
{ op_4210_0_comp_ff, 16912, 0x00000000 }, /* CLR */
{ op_4218_0_comp_ff, 16920, 0x00000000 }, /* CLR */
{ op_4220_0_comp_ff, 16928, 0x00000000 }, /* CLR */
{ op_4228_0_comp_ff, 16936, 0x00000002 }, /* CLR */
{ op_4230_0_comp_ff, 16944, 0x00000002 }, /* CLR */
{ op_4238_0_comp_ff, 16952, 0x00000002 }, /* CLR */
{ op_4239_0_comp_ff, 16953, 0x00000002 }, /* CLR */
{ op_4240_0_comp_ff, 16960, 0x00000000 }, /* CLR */
{ op_4250_0_comp_ff, 16976, 0x00000000 }, /* CLR */
{ op_4258_0_comp_ff, 16984, 0x00000000 }, /* CLR */
{ op_4260_0_comp_ff, 16992, 0x00000000 }, /* CLR */
{ op_4268_0_comp_ff, 17000, 0x00000002 }, /* CLR */
{ op_4270_0_comp_ff, 17008, 0x00000002 }, /* CLR */
{ op_4278_0_comp_ff, 17016, 0x00000002 }, /* CLR */
{ op_4279_0_comp_ff, 17017, 0x00000002 }, /* CLR */
{ op_4280_0_comp_ff, 17024, 0x00000000 }, /* CLR */
{ op_4290_0_comp_ff, 17040, 0x00000000 }, /* CLR */
{ op_4298_0_comp_ff, 17048, 0x00000000 }, /* CLR */
{ op_42a0_0_comp_ff, 17056, 0x00000000 }, /* CLR */
{ op_42a8_0_comp_ff, 17064, 0x00000002 }, /* CLR */
{ op_42b0_0_comp_ff, 17072, 0x00000002 }, /* CLR */
{ op_42b8_0_comp_ff, 17080, 0x00000002 }, /* CLR */
{ op_42b9_0_comp_ff, 17081, 0x00000002 }, /* CLR */
{ NULL, 17088, 0x00000001 }, /* MVSR2 */
{ NULL, 17104, 0x00000001 }, /* MVSR2 */
{ NULL, 17112, 0x00000001 }, /* MVSR2 */
{ NULL, 17120, 0x00000001 }, /* MVSR2 */
{ NULL, 17128, 0x00000001 }, /* MVSR2 */
{ NULL, 17136, 0x00000001 }, /* MVSR2 */
{ NULL, 17144, 0x00000001 }, /* MVSR2 */
{ NULL, 17145, 0x00000001 }, /* MVSR2 */
{ op_4400_0_comp_ff, 17408, 0x00000000 }, /* NEG */
{ op_4410_0_comp_ff, 17424, 0x00000000 }, /* NEG */
{ op_4418_0_comp_ff, 17432, 0x00000000 }, /* NEG */
{ op_4420_0_comp_ff, 17440, 0x00000000 }, /* NEG */
{ op_4428_0_comp_ff, 17448, 0x00000002 }, /* NEG */
{ op_4430_0_comp_ff, 17456, 0x00000002 }, /* NEG */
{ op_4438_0_comp_ff, 17464, 0x00000002 }, /* NEG */
{ op_4439_0_comp_ff, 17465, 0x00000002 }, /* NEG */
{ op_4440_0_comp_ff, 17472, 0x00000000 }, /* NEG */
{ op_4450_0_comp_ff, 17488, 0x00000000 }, /* NEG */
{ op_4458_0_comp_ff, 17496, 0x00000000 }, /* NEG */
{ op_4460_0_comp_ff, 17504, 0x00000000 }, /* NEG */
{ op_4468_0_comp_ff, 17512, 0x00000002 }, /* NEG */
{ op_4470_0_comp_ff, 17520, 0x00000002 }, /* NEG */
{ op_4478_0_comp_ff, 17528, 0x00000002 }, /* NEG */
{ op_4479_0_comp_ff, 17529, 0x00000002 }, /* NEG */
{ op_4480_0_comp_ff, 17536, 0x00000000 }, /* NEG */
{ op_4490_0_comp_ff, 17552, 0x00000000 }, /* NEG */
{ op_4498_0_comp_ff, 17560, 0x00000000 }, /* NEG */
{ op_44a0_0_comp_ff, 17568, 0x00000000 }, /* NEG */
{ op_44a8_0_comp_ff, 17576, 0x00000002 }, /* NEG */
{ op_44b0_0_comp_ff, 17584, 0x00000002 }, /* NEG */
{ op_44b8_0_comp_ff, 17592, 0x00000002 }, /* NEG */
{ op_44b9_0_comp_ff, 17593, 0x00000002 }, /* NEG */
{ NULL, 17600, 0x00000001 }, /* MV2SR */
{ NULL, 17616, 0x00000001 }, /* MV2SR */
{ NULL, 17624, 0x00000001 }, /* MV2SR */
{ NULL, 17632, 0x00000001 }, /* MV2SR */
{ NULL, 17640, 0x00000001 }, /* MV2SR */
{ NULL, 17648, 0x00000001 }, /* MV2SR */
{ NULL, 17656, 0x00000001 }, /* MV2SR */
{ NULL, 17657, 0x00000001 }, /* MV2SR */
{ NULL, 17658, 0x00000001 }, /* MV2SR */
{ NULL, 17659, 0x00000001 }, /* MV2SR */
{ NULL, 17660, 0x00000001 }, /* MV2SR */
{ op_4600_0_comp_ff, 17920, 0x00000000 }, /* NOT */
{ op_4610_0_comp_ff, 17936, 0x00000000 }, /* NOT */
{ op_4618_0_comp_ff, 17944, 0x00000000 }, /* NOT */
{ op_4620_0_comp_ff, 17952, 0x00000000 }, /* NOT */
{ op_4628_0_comp_ff, 17960, 0x00000002 }, /* NOT */
{ op_4630_0_comp_ff, 17968, 0x00000002 }, /* NOT */
{ op_4638_0_comp_ff, 17976, 0x00000002 }, /* NOT */
{ op_4639_0_comp_ff, 17977, 0x00000002 }, /* NOT */
{ op_4640_0_comp_ff, 17984, 0x00000000 }, /* NOT */
{ op_4650_0_comp_ff, 18000, 0x00000000 }, /* NOT */
{ op_4658_0_comp_ff, 18008, 0x00000000 }, /* NOT */
{ op_4660_0_comp_ff, 18016, 0x00000000 }, /* NOT */
{ op_4668_0_comp_ff, 18024, 0x00000002 }, /* NOT */
{ op_4670_0_comp_ff, 18032, 0x00000002 }, /* NOT */
{ op_4678_0_comp_ff, 18040, 0x00000002 }, /* NOT */
{ op_4679_0_comp_ff, 18041, 0x00000002 }, /* NOT */
{ op_4680_0_comp_ff, 18048, 0x00000000 }, /* NOT */
{ op_4690_0_comp_ff, 18064, 0x00000000 }, /* NOT */
{ op_4698_0_comp_ff, 18072, 0x00000000 }, /* NOT */
{ op_46a0_0_comp_ff, 18080, 0x00000000 }, /* NOT */
{ op_46a8_0_comp_ff, 18088, 0x00000002 }, /* NOT */
{ op_46b0_0_comp_ff, 18096, 0x00000002 }, /* NOT */
{ op_46b8_0_comp_ff, 18104, 0x00000002 }, /* NOT */
{ op_46b9_0_comp_ff, 18105, 0x00000002 }, /* NOT */
{ NULL, 18112, 0x00000001 }, /* MV2SR */
{ NULL, 18128, 0x00000001 }, /* MV2SR */
{ NULL, 18136, 0x00000001 }, /* MV2SR */
{ NULL, 18144, 0x00000001 }, /* MV2SR */
{ NULL, 18152, 0x00000001 }, /* MV2SR */
{ NULL, 18160, 0x00000001 }, /* MV2SR */
{ NULL, 18168, 0x00000001 }, /* MV2SR */
{ NULL, 18169, 0x00000001 }, /* MV2SR */
{ NULL, 18170, 0x00000001 }, /* MV2SR */
{ NULL, 18171, 0x00000001 }, /* MV2SR */
{ NULL, 18172, 0x00000001 }, /* MV2SR */
#ifdef CPU_AARCH64
{ op_4800_0_comp_ff, 18432, 0x00000008 }, /* NBCD */
#else
{ NULL, 18432, 0x00000000 }, /* NBCD */
#endif
{ op_4808_0_comp_ff, 18440, 0x00000002 }, /* LINK */
#ifdef CPU_AARCH64
{ op_4810_0_comp_ff, 18448, 0x00000008 }, /* NBCD */
#else
{ NULL, 18448, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4818_0_comp_ff, 18456, 0x00000008 }, /* NBCD */
#else
{ NULL, 18456, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4820_0_comp_ff, 18464, 0x00000008 }, /* NBCD */
#else
{ NULL, 18464, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4828_0_comp_ff, 18472, 0x00000008 }, /* NBCD */
#else
{ NULL, 18472, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4830_0_comp_ff, 18480, 0x00000008 }, /* NBCD */
#else
{ NULL, 18480, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4838_0_comp_ff, 18488, 0x00000008 }, /* NBCD */
#else
{ NULL, 18488, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4839_0_comp_ff, 18489, 0x00000008 }, /* NBCD */
#else
{ NULL, 18489, 0x00000000 }, /* NBCD */
#endif
{ op_4840_0_comp_ff, 18496, 0x00000000 }, /* SWAP */
{ NULL, 18504, 0x00000001 }, /* BKPT */
{ op_4850_0_comp_ff, 18512, 0x00000000 }, /* PEA */
{ op_4868_0_comp_ff, 18536, 0x00000002 }, /* PEA */
{ op_4870_0_comp_ff, 18544, 0x00000002 }, /* PEA */
{ op_4878_0_comp_ff, 18552, 0x00000002 }, /* PEA */
{ op_4879_0_comp_ff, 18553, 0x00000002 }, /* PEA */
{ op_487a_0_comp_ff, 18554, 0x00000002 }, /* PEA */
{ op_487b_0_comp_ff, 18555, 0x00000002 }, /* PEA */
{ op_4880_0_comp_ff, 18560, 0x00000000 }, /* EXT */
{ op_4890_0_comp_ff, 18576, 0x00000002 }, /* MVMLE */
{ op_48a0_0_comp_ff, 18592, 0x00000002 }, /* MVMLE */
{ op_48a8_0_comp_ff, 18600, 0x00000002 }, /* MVMLE */
{ op_48b0_0_comp_ff, 18608, 0x00000002 }, /* MVMLE */
{ op_48b8_0_comp_ff, 18616, 0x00000002 }, /* MVMLE */
{ op_48b9_0_comp_ff, 18617, 0x00000002 }, /* MVMLE */
{ op_48c0_0_comp_ff, 18624, 0x00000000 }, /* EXT */
{ op_48d0_0_comp_ff, 18640, 0x00000002 }, /* MVMLE */
{ op_48e0_0_comp_ff, 18656, 0x00000002 }, /* MVMLE */
{ op_48e8_0_comp_ff, 18664, 0x00000002 }, /* MVMLE */
{ op_48f0_0_comp_ff, 18672, 0x00000002 }, /* MVMLE */
{ op_48f8_0_comp_ff, 18680, 0x00000002 }, /* MVMLE */
{ op_48f9_0_comp_ff, 18681, 0x00000002 }, /* MVMLE */
{ op_49c0_0_comp_ff, 18880, 0x00000000 }, /* EXT */
{ op_4a00_0_comp_ff, 18944, 0x00000000 }, /* TST */
{ op_4a10_0_comp_ff, 18960, 0x00000000 }, /* TST */
{ op_4a18_0_comp_ff, 18968, 0x00000000 }, /* TST */
{ op_4a20_0_comp_ff, 18976, 0x00000000 }, /* TST */
{ op_4a28_0_comp_ff, 18984, 0x00000002 }, /* TST */
{ op_4a30_0_comp_ff, 18992, 0x00000002 }, /* TST */
{ op_4a38_0_comp_ff, 19000, 0x00000002 }, /* TST */
{ op_4a39_0_comp_ff, 19001, 0x00000002 }, /* TST */
{ op_4a3a_0_comp_ff, 19002, 0x00000002 }, /* TST */
{ op_4a3b_0_comp_ff, 19003, 0x00000002 }, /* TST */
{ op_4a3c_0_comp_ff, 19004, 0x00000002 }, /* TST */
{ op_4a40_0_comp_ff, 19008, 0x00000000 }, /* TST */
{ op_4a48_0_comp_ff, 19016, 0x00000000 }, /* TST */
{ op_4a50_0_comp_ff, 19024, 0x00000000 }, /* TST */
{ op_4a58_0_comp_ff, 19032, 0x00000000 }, /* TST */
{ op_4a60_0_comp_ff, 19040, 0x00000000 }, /* TST */
{ op_4a68_0_comp_ff, 19048, 0x00000002 }, /* TST */
{ op_4a70_0_comp_ff, 19056, 0x00000002 }, /* TST */
{ op_4a78_0_comp_ff, 19064, 0x00000002 }, /* TST */
{ op_4a79_0_comp_ff, 19065, 0x00000002 }, /* TST */
{ op_4a7a_0_comp_ff, 19066, 0x00000002 }, /* TST */
{ op_4a7b_0_comp_ff, 19067, 0x00000002 }, /* TST */
{ op_4a7c_0_comp_ff, 19068, 0x00000002 }, /* TST */
{ op_4a80_0_comp_ff, 19072, 0x00000000 }, /* TST */
{ op_4a88_0_comp_ff, 19080, 0x00000000 }, /* TST */
{ op_4a90_0_comp_ff, 19088, 0x00000000 }, /* TST */
{ op_4a98_0_comp_ff, 19096, 0x00000000 }, /* TST */
{ op_4aa0_0_comp_ff, 19104, 0x00000000 }, /* TST */
{ op_4aa8_0_comp_ff, 19112, 0x00000002 }, /* TST */
{ op_4ab0_0_comp_ff, 19120, 0x00000002 }, /* TST */
{ op_4ab8_0_comp_ff, 19128, 0x00000002 }, /* TST */
{ op_4ab9_0_comp_ff, 19129, 0x00000002 }, /* TST */
{ op_4aba_0_comp_ff, 19130, 0x00000002 }, /* TST */
{ op_4abb_0_comp_ff, 19131, 0x00000002 }, /* TST */
{ op_4abc_0_comp_ff, 19132, 0x00000002 }, /* TST */
{ NULL, 19136, 0x00000000 }, /* TAS */
{ NULL, 19152, 0x00000000 }, /* TAS */
{ NULL, 19160, 0x00000000 }, /* TAS */
{ NULL, 19168, 0x00000000 }, /* TAS */
{ NULL, 19176, 0x00000000 }, /* TAS */
{ NULL, 19184, 0x00000000 }, /* TAS */
{ NULL, 19192, 0x00000000 }, /* TAS */
{ NULL, 19193, 0x00000000 }, /* TAS */
{ op_4c00_0_comp_ff, 19456, 0x00000002 }, /* MULL */
{ op_4c10_0_comp_ff, 19472, 0x00000002 }, /* MULL */
{ op_4c18_0_comp_ff, 19480, 0x00000002 }, /* MULL */
{ op_4c20_0_comp_ff, 19488, 0x00000002 }, /* MULL */
{ op_4c28_0_comp_ff, 19496, 0x00000002 }, /* MULL */
{ op_4c30_0_comp_ff, 19504, 0x00000002 }, /* MULL */
{ op_4c38_0_comp_ff, 19512, 0x00000002 }, /* MULL */
{ op_4c39_0_comp_ff, 19513, 0x00000002 }, /* MULL */
{ op_4c3a_0_comp_ff, 19514, 0x00000002 }, /* MULL */
{ op_4c3b_0_comp_ff, 19515, 0x00000002 }, /* MULL */
{ op_4c3c_0_comp_ff, 19516, 0x00000002 }, /* MULL */
{ op_4c40_0_comp_ff, 19520, 0x00000002 }, /* DIVL */
{ op_4c50_0_comp_ff, 19536, 0x00000002 }, /* DIVL */
{ op_4c58_0_comp_ff, 19544, 0x00000002 }, /* DIVL */
{ op_4c60_0_comp_ff, 19552, 0x00000002 }, /* DIVL */
{ op_4c68_0_comp_ff, 19560, 0x00000002 }, /* DIVL */
{ op_4c70_0_comp_ff, 19568, 0x00000002 }, /* DIVL */
{ op_4c78_0_comp_ff, 19576, 0x00000002 }, /* DIVL */
{ op_4c79_0_comp_ff, 19577, 0x00000002 }, /* DIVL */
{ op_4c7a_0_comp_ff, 19578, 0x00000002 }, /* DIVL */
{ op_4c7b_0_comp_ff, 19579, 0x00000002 }, /* DIVL */
{ op_4c7c_0_comp_ff, 19580, 0x00000002 }, /* DIVL */
{ op_4c90_0_comp_ff, 19600, 0x00000002 }, /* MVMEL */
{ op_4c98_0_comp_ff, 19608, 0x00000002 }, /* MVMEL */
{ op_4ca8_0_comp_ff, 19624, 0x00000002 }, /* MVMEL */
{ op_4cb0_0_comp_ff, 19632, 0x00000002 }, /* MVMEL */
{ op_4cb8_0_comp_ff, 19640, 0x00000002 }, /* MVMEL */
{ op_4cb9_0_comp_ff, 19641, 0x00000002 }, /* MVMEL */
{ op_4cba_0_comp_ff, 19642, 0x00000002 }, /* MVMEL */
{ op_4cbb_0_comp_ff, 19643, 0x00000002 }, /* MVMEL */
{ op_4cd0_0_comp_ff, 19664, 0x00000002 }, /* MVMEL */
{ op_4cd8_0_comp_ff, 19672, 0x00000002 }, /* MVMEL */
{ op_4ce8_0_comp_ff, 19688, 0x00000002 }, /* MVMEL */
{ op_4cf0_0_comp_ff, 19696, 0x00000002 }, /* MVMEL */
{ op_4cf8_0_comp_ff, 19704, 0x00000002 }, /* MVMEL */
{ op_4cf9_0_comp_ff, 19705, 0x00000002 }, /* MVMEL */
{ op_4cfa_0_comp_ff, 19706, 0x00000002 }, /* MVMEL */
{ op_4cfb_0_comp_ff, 19707, 0x00000002 }, /* MVMEL */
{ NULL, 20032, 0x00000001 }, /* TRAP */
{ op_4e50_0_comp_ff, 20048, 0x00000002 }, /* LINK */
{ op_4e58_0_comp_ff, 20056, 0x00000000 }, /* UNLK */
{ NULL, 20064, 0x00000001 }, /* MVR2USP */
{ NULL, 20072, 0x00000001 }, /* MVUSP2R */
{ NULL, 20080, 0x00000001 }, /* RESET */
{ op_4e71_0_comp_ff, 20081, 0x00000000 }, /* NOP */
{ NULL, 20082, 0x00000001 }, /* STOP */
{ NULL, 20083, 0x00000001 }, /* RTE */
{ op_4e74_0_comp_ff, 20084, 0x00000003 }, /* RTD */
{ op_4e75_0_comp_ff, 20085, 0x00000001 }, /* RTS */
{ NULL, 20086, 0x00000001 }, /* TRAPV */
{ NULL, 20087, 0x00000001 }, /* RTR */
{ NULL, 20090, 0x00000001 }, /* MOVEC2 */
{ NULL, 20091, 0x00000001 }, /* MOVE2C */
{ op_4e90_0_comp_ff, 20112, 0x00000001 }, /* JSR */
{ op_4ea8_0_comp_ff, 20136, 0x00000003 }, /* JSR */
{ op_4eb0_0_comp_ff, 20144, 0x00000003 }, /* JSR */
{ op_4eb8_0_comp_ff, 20152, 0x00000003 }, /* JSR */
{ op_4eb9_0_comp_ff, 20153, 0x00000003 }, /* JSR */
{ op_4eba_0_comp_ff, 20154, 0x00000003 }, /* JSR */
{ op_4ebb_0_comp_ff, 20155, 0x00000003 }, /* JSR */
{ op_4ed0_0_comp_ff, 20176, 0x00000001 }, /* JMP */
{ op_4ee8_0_comp_ff, 20200, 0x00000003 }, /* JMP */
{ op_4ef0_0_comp_ff, 20208, 0x00000003 }, /* JMP */
{ op_4ef8_0_comp_ff, 20216, 0x00000003 }, /* JMP */
{ op_4ef9_0_comp_ff, 20217, 0x00000003 }, /* JMP */
{ op_4efa_0_comp_ff, 20218, 0x00000003 }, /* JMP */
{ op_4efb_0_comp_ff, 20219, 0x00000003 }, /* JMP */
{ op_5000_0_comp_ff, 20480, 0x00000000 }, /* ADD */
{ op_5010_0_comp_ff, 20496, 0x00000000 }, /* ADD */
{ op_5018_0_comp_ff, 20504, 0x00000000 }, /* ADD */
{ op_5020_0_comp_ff, 20512, 0x00000000 }, /* ADD */
{ op_5028_0_comp_ff, 20520, 0x00000002 }, /* ADD */
{ op_5030_0_comp_ff, 20528, 0x00000002 }, /* ADD */
{ op_5038_0_comp_ff, 20536, 0x00000002 }, /* ADD */
{ op_5039_0_comp_ff, 20537, 0x00000002 }, /* ADD */
{ op_5040_0_comp_ff, 20544, 0x00000000 }, /* ADD */
{ op_5048_0_comp_ff, 20552, 0x00000000 }, /* ADDA */
{ op_5050_0_comp_ff, 20560, 0x00000000 }, /* ADD */
{ op_5058_0_comp_ff, 20568, 0x00000000 }, /* ADD */
{ op_5060_0_comp_ff, 20576, 0x00000000 }, /* ADD */
{ op_5068_0_comp_ff, 20584, 0x00000002 }, /* ADD */
{ op_5070_0_comp_ff, 20592, 0x00000002 }, /* ADD */
{ op_5078_0_comp_ff, 20600, 0x00000002 }, /* ADD */
{ op_5079_0_comp_ff, 20601, 0x00000002 }, /* ADD */
{ op_5080_0_comp_ff, 20608, 0x00000000 }, /* ADD */
{ op_5088_0_comp_ff, 20616, 0x00000000 }, /* ADDA */
{ op_5090_0_comp_ff, 20624, 0x00000000 }, /* ADD */
{ op_5098_0_comp_ff, 20632, 0x00000000 }, /* ADD */
{ op_50a0_0_comp_ff, 20640, 0x00000000 }, /* ADD */
{ op_50a8_0_comp_ff, 20648, 0x00000002 }, /* ADD */
{ op_50b0_0_comp_ff, 20656, 0x00000002 }, /* ADD */
{ op_50b8_0_comp_ff, 20664, 0x00000002 }, /* ADD */
{ op_50b9_0_comp_ff, 20665, 0x00000002 }, /* ADD */
{ op_50c0_0_comp_ff, 20672, 0x00000000 }, /* Scc */
{ op_50c8_0_comp_ff, 20680, 0x00000003 }, /* DBcc */
{ op_50d0_0_comp_ff, 20688, 0x00000000 }, /* Scc */
{ op_50d8_0_comp_ff, 20696, 0x00000000 }, /* Scc */
{ op_50e0_0_comp_ff, 20704, 0x00000000 }, /* Scc */
{ op_50e8_0_comp_ff, 20712, 0x00000002 }, /* Scc */
{ op_50f0_0_comp_ff, 20720, 0x00000002 }, /* Scc */
{ op_50f8_0_comp_ff, 20728, 0x00000002 }, /* Scc */
{ op_50f9_0_comp_ff, 20729, 0x00000002 }, /* Scc */
{ NULL, 20730, 0x00000001 }, /* TRAPcc */
{ NULL, 20731, 0x00000001 }, /* TRAPcc */
{ NULL, 20732, 0x00000001 }, /* TRAPcc */
{ op_5100_0_comp_ff, 20736, 0x00000000 }, /* SUB */
{ op_5110_0_comp_ff, 20752, 0x00000000 }, /* SUB */
{ op_5118_0_comp_ff, 20760, 0x00000000 }, /* SUB */
{ op_5120_0_comp_ff, 20768, 0x00000000 }, /* SUB */
{ op_5128_0_comp_ff, 20776, 0x00000002 }, /* SUB */
{ op_5130_0_comp_ff, 20784, 0x00000002 }, /* SUB */
{ op_5138_0_comp_ff, 20792, 0x00000002 }, /* SUB */
{ op_5139_0_comp_ff, 20793, 0x00000002 }, /* SUB */
{ op_5140_0_comp_ff, 20800, 0x00000000 }, /* SUB */
{ op_5148_0_comp_ff, 20808, 0x00000000 }, /* SUBA */
{ op_5150_0_comp_ff, 20816, 0x00000000 }, /* SUB */
{ op_5158_0_comp_ff, 20824, 0x00000000 }, /* SUB */
{ op_5160_0_comp_ff, 20832, 0x00000000 }, /* SUB */
{ op_5168_0_comp_ff, 20840, 0x00000002 }, /* SUB */
{ op_5170_0_comp_ff, 20848, 0x00000002 }, /* SUB */
{ op_5178_0_comp_ff, 20856, 0x00000002 }, /* SUB */
{ op_5179_0_comp_ff, 20857, 0x00000002 }, /* SUB */
{ op_5180_0_comp_ff, 20864, 0x00000000 }, /* SUB */
{ op_5188_0_comp_ff, 20872, 0x00000000 }, /* SUBA */
{ op_5190_0_comp_ff, 20880, 0x00000000 }, /* SUB */
{ op_5198_0_comp_ff, 20888, 0x00000000 }, /* SUB */
{ op_51a0_0_comp_ff, 20896, 0x00000000 }, /* SUB */
{ op_51a8_0_comp_ff, 20904, 0x00000002 }, /* SUB */
{ op_51b0_0_comp_ff, 20912, 0x00000002 }, /* SUB */
{ op_51b8_0_comp_ff, 20920, 0x00000002 }, /* SUB */
{ op_51b9_0_comp_ff, 20921, 0x00000002 }, /* SUB */
{ op_51c0_0_comp_ff, 20928, 0x00000000 }, /* Scc */
{ op_51c8_0_comp_ff, 20936, 0x00000003 }, /* DBcc */
{ op_51d0_0_comp_ff, 20944, 0x00000000 }, /* Scc */
{ op_51d8_0_comp_ff, 20952, 0x00000000 }, /* Scc */
{ op_51e0_0_comp_ff, 20960, 0x00000000 }, /* Scc */
{ op_51e8_0_comp_ff, 20968, 0x00000002 }, /* Scc */
{ op_51f0_0_comp_ff, 20976, 0x00000002 }, /* Scc */
{ op_51f8_0_comp_ff, 20984, 0x00000002 }, /* Scc */
{ op_51f9_0_comp_ff, 20985, 0x00000002 }, /* Scc */
{ NULL, 20986, 0x00000001 }, /* TRAPcc */
{ NULL, 20987, 0x00000001 }, /* TRAPcc */
{ NULL, 20988, 0x00000001 }, /* TRAPcc */
{ op_52c0_0_comp_ff, 21184, 0x00000000 }, /* Scc */
{ op_52c8_0_comp_ff, 21192, 0x00000003 }, /* DBcc */
{ op_52d0_0_comp_ff, 21200, 0x00000000 }, /* Scc */
{ op_52d8_0_comp_ff, 21208, 0x00000000 }, /* Scc */
{ op_52e0_0_comp_ff, 21216, 0x00000000 }, /* Scc */
{ op_52e8_0_comp_ff, 21224, 0x00000002 }, /* Scc */
{ op_52f0_0_comp_ff, 21232, 0x00000002 }, /* Scc */
{ op_52f8_0_comp_ff, 21240, 0x00000002 }, /* Scc */
{ op_52f9_0_comp_ff, 21241, 0x00000002 }, /* Scc */
{ NULL, 21242, 0x00000001 }, /* TRAPcc */
{ NULL, 21243, 0x00000001 }, /* TRAPcc */
{ NULL, 21244, 0x00000001 }, /* TRAPcc */
{ op_53c0_0_comp_ff, 21440, 0x00000000 }, /* Scc */
{ op_53c8_0_comp_ff, 21448, 0x00000003 }, /* DBcc */
{ op_53d0_0_comp_ff, 21456, 0x00000000 }, /* Scc */
{ op_53d8_0_comp_ff, 21464, 0x00000000 }, /* Scc */
{ op_53e0_0_comp_ff, 21472, 0x00000000 }, /* Scc */
{ op_53e8_0_comp_ff, 21480, 0x00000002 }, /* Scc */
{ op_53f0_0_comp_ff, 21488, 0x00000002 }, /* Scc */
{ op_53f8_0_comp_ff, 21496, 0x00000002 }, /* Scc */
{ op_53f9_0_comp_ff, 21497, 0x00000002 }, /* Scc */
{ NULL, 21498, 0x00000001 }, /* TRAPcc */
{ NULL, 21499, 0x00000001 }, /* TRAPcc */
{ NULL, 21500, 0x00000001 }, /* TRAPcc */
{ op_54c0_0_comp_ff, 21696, 0x00000000 }, /* Scc */
{ op_54c8_0_comp_ff, 21704, 0x00000003 }, /* DBcc */
{ op_54d0_0_comp_ff, 21712, 0x00000000 }, /* Scc */
{ op_54d8_0_comp_ff, 21720, 0x00000000 }, /* Scc */
{ op_54e0_0_comp_ff, 21728, 0x00000000 }, /* Scc */
{ op_54e8_0_comp_ff, 21736, 0x00000002 }, /* Scc */
{ op_54f0_0_comp_ff, 21744, 0x00000002 }, /* Scc */
{ op_54f8_0_comp_ff, 21752, 0x00000002 }, /* Scc */
{ op_54f9_0_comp_ff, 21753, 0x00000002 }, /* Scc */
{ NULL, 21754, 0x00000001 }, /* TRAPcc */
{ NULL, 21755, 0x00000001 }, /* TRAPcc */
{ NULL, 21756, 0x00000001 }, /* TRAPcc */
{ op_55c0_0_comp_ff, 21952, 0x00000000 }, /* Scc */
{ op_55c8_0_comp_ff, 21960, 0x00000003 }, /* DBcc */
{ op_55d0_0_comp_ff, 21968, 0x00000000 }, /* Scc */
{ op_55d8_0_comp_ff, 21976, 0x00000000 }, /* Scc */
{ op_55e0_0_comp_ff, 21984, 0x00000000 }, /* Scc */
{ op_55e8_0_comp_ff, 21992, 0x00000002 }, /* Scc */
{ op_55f0_0_comp_ff, 22000, 0x00000002 }, /* Scc */
{ op_55f8_0_comp_ff, 22008, 0x00000002 }, /* Scc */
{ op_55f9_0_comp_ff, 22009, 0x00000002 }, /* Scc */
{ NULL, 22010, 0x00000001 }, /* TRAPcc */
{ NULL, 22011, 0x00000001 }, /* TRAPcc */
{ NULL, 22012, 0x00000001 }, /* TRAPcc */
{ op_56c0_0_comp_ff, 22208, 0x00000000 }, /* Scc */
{ op_56c8_0_comp_ff, 22216, 0x00000003 }, /* DBcc */
{ op_56d0_0_comp_ff, 22224, 0x00000000 }, /* Scc */
{ op_56d8_0_comp_ff, 22232, 0x00000000 }, /* Scc */
{ op_56e0_0_comp_ff, 22240, 0x00000000 }, /* Scc */
{ op_56e8_0_comp_ff, 22248, 0x00000002 }, /* Scc */
{ op_56f0_0_comp_ff, 22256, 0x00000002 }, /* Scc */
{ op_56f8_0_comp_ff, 22264, 0x00000002 }, /* Scc */
{ op_56f9_0_comp_ff, 22265, 0x00000002 }, /* Scc */
{ NULL, 22266, 0x00000001 }, /* TRAPcc */
{ NULL, 22267, 0x00000001 }, /* TRAPcc */
{ NULL, 22268, 0x00000001 }, /* TRAPcc */
{ op_57c0_0_comp_ff, 22464, 0x00000000 }, /* Scc */
{ op_57c8_0_comp_ff, 22472, 0x00000003 }, /* DBcc */
{ op_57d0_0_comp_ff, 22480, 0x00000000 }, /* Scc */
{ op_57d8_0_comp_ff, 22488, 0x00000000 }, /* Scc */
{ op_57e0_0_comp_ff, 22496, 0x00000000 }, /* Scc */
{ op_57e8_0_comp_ff, 22504, 0x00000002 }, /* Scc */
{ op_57f0_0_comp_ff, 22512, 0x00000002 }, /* Scc */
{ op_57f8_0_comp_ff, 22520, 0x00000002 }, /* Scc */
{ op_57f9_0_comp_ff, 22521, 0x00000002 }, /* Scc */
{ NULL, 22522, 0x00000001 }, /* TRAPcc */
{ NULL, 22523, 0x00000001 }, /* TRAPcc */
{ NULL, 22524, 0x00000001 }, /* TRAPcc */
{ op_58c0_0_comp_ff, 22720, 0x00000000 }, /* Scc */
{ op_58c8_0_comp_ff, 22728, 0x00000003 }, /* DBcc */
{ op_58d0_0_comp_ff, 22736, 0x00000000 }, /* Scc */
{ op_58d8_0_comp_ff, 22744, 0x00000000 }, /* Scc */
{ op_58e0_0_comp_ff, 22752, 0x00000000 }, /* Scc */
{ op_58e8_0_comp_ff, 22760, 0x00000002 }, /* Scc */
{ op_58f0_0_comp_ff, 22768, 0x00000002 }, /* Scc */
{ op_58f8_0_comp_ff, 22776, 0x00000002 }, /* Scc */
{ op_58f9_0_comp_ff, 22777, 0x00000002 }, /* Scc */
{ NULL, 22778, 0x00000001 }, /* TRAPcc */
{ NULL, 22779, 0x00000001 }, /* TRAPcc */
{ NULL, 22780, 0x00000001 }, /* TRAPcc */
{ op_59c0_0_comp_ff, 22976, 0x00000000 }, /* Scc */
{ op_59c8_0_comp_ff, 22984, 0x00000003 }, /* DBcc */
{ op_59d0_0_comp_ff, 22992, 0x00000000 }, /* Scc */
{ op_59d8_0_comp_ff, 23000, 0x00000000 }, /* Scc */
{ op_59e0_0_comp_ff, 23008, 0x00000000 }, /* Scc */
{ op_59e8_0_comp_ff, 23016, 0x00000002 }, /* Scc */
{ op_59f0_0_comp_ff, 23024, 0x00000002 }, /* Scc */
{ op_59f8_0_comp_ff, 23032, 0x00000002 }, /* Scc */
{ op_59f9_0_comp_ff, 23033, 0x00000002 }, /* Scc */
{ NULL, 23034, 0x00000001 }, /* TRAPcc */
{ NULL, 23035, 0x00000001 }, /* TRAPcc */
{ NULL, 23036, 0x00000001 }, /* TRAPcc */
{ op_5ac0_0_comp_ff, 23232, 0x00000000 }, /* Scc */
{ op_5ac8_0_comp_ff, 23240, 0x00000003 }, /* DBcc */
{ op_5ad0_0_comp_ff, 23248, 0x00000000 }, /* Scc */
{ op_5ad8_0_comp_ff, 23256, 0x00000000 }, /* Scc */
{ op_5ae0_0_comp_ff, 23264, 0x00000000 }, /* Scc */
{ op_5ae8_0_comp_ff, 23272, 0x00000002 }, /* Scc */
{ op_5af0_0_comp_ff, 23280, 0x00000002 }, /* Scc */
{ op_5af8_0_comp_ff, 23288, 0x00000002 }, /* Scc */
{ op_5af9_0_comp_ff, 23289, 0x00000002 }, /* Scc */
{ NULL, 23290, 0x00000001 }, /* TRAPcc */
{ NULL, 23291, 0x00000001 }, /* TRAPcc */
{ NULL, 23292, 0x00000001 }, /* TRAPcc */
{ op_5bc0_0_comp_ff, 23488, 0x00000000 }, /* Scc */
{ op_5bc8_0_comp_ff, 23496, 0x00000003 }, /* DBcc */
{ op_5bd0_0_comp_ff, 23504, 0x00000000 }, /* Scc */
{ op_5bd8_0_comp_ff, 23512, 0x00000000 }, /* Scc */
{ op_5be0_0_comp_ff, 23520, 0x00000000 }, /* Scc */
{ op_5be8_0_comp_ff, 23528, 0x00000002 }, /* Scc */
{ op_5bf0_0_comp_ff, 23536, 0x00000002 }, /* Scc */
{ op_5bf8_0_comp_ff, 23544, 0x00000002 }, /* Scc */
{ op_5bf9_0_comp_ff, 23545, 0x00000002 }, /* Scc */
{ NULL, 23546, 0x00000001 }, /* TRAPcc */
{ NULL, 23547, 0x00000001 }, /* TRAPcc */
{ NULL, 23548, 0x00000001 }, /* TRAPcc */
{ op_5cc0_0_comp_ff, 23744, 0x00000000 }, /* Scc */
{ op_5cc8_0_comp_ff, 23752, 0x00000003 }, /* DBcc */
{ op_5cd0_0_comp_ff, 23760, 0x00000000 }, /* Scc */
{ op_5cd8_0_comp_ff, 23768, 0x00000000 }, /* Scc */
{ op_5ce0_0_comp_ff, 23776, 0x00000000 }, /* Scc */
{ op_5ce8_0_comp_ff, 23784, 0x00000002 }, /* Scc */
{ op_5cf0_0_comp_ff, 23792, 0x00000002 }, /* Scc */
{ op_5cf8_0_comp_ff, 23800, 0x00000002 }, /* Scc */
{ op_5cf9_0_comp_ff, 23801, 0x00000002 }, /* Scc */
{ NULL, 23802, 0x00000001 }, /* TRAPcc */
{ NULL, 23803, 0x00000001 }, /* TRAPcc */
{ NULL, 23804, 0x00000001 }, /* TRAPcc */
{ op_5dc0_0_comp_ff, 24000, 0x00000000 }, /* Scc */
{ op_5dc8_0_comp_ff, 24008, 0x00000003 }, /* DBcc */
{ op_5dd0_0_comp_ff, 24016, 0x00000000 }, /* Scc */
{ op_5dd8_0_comp_ff, 24024, 0x00000000 }, /* Scc */
{ op_5de0_0_comp_ff, 24032, 0x00000000 }, /* Scc */
{ op_5de8_0_comp_ff, 24040, 0x00000002 }, /* Scc */
{ op_5df0_0_comp_ff, 24048, 0x00000002 }, /* Scc */
{ op_5df8_0_comp_ff, 24056, 0x00000002 }, /* Scc */
{ op_5df9_0_comp_ff, 24057, 0x00000002 }, /* Scc */
{ NULL, 24058, 0x00000001 }, /* TRAPcc */
{ NULL, 24059, 0x00000001 }, /* TRAPcc */
{ NULL, 24060, 0x00000001 }, /* TRAPcc */
{ op_5ec0_0_comp_ff, 24256, 0x00000000 }, /* Scc */
{ op_5ec8_0_comp_ff, 24264, 0x00000003 }, /* DBcc */
{ op_5ed0_0_comp_ff, 24272, 0x00000000 }, /* Scc */
{ op_5ed8_0_comp_ff, 24280, 0x00000000 }, /* Scc */
{ op_5ee0_0_comp_ff, 24288, 0x00000000 }, /* Scc */
{ op_5ee8_0_comp_ff, 24296, 0x00000002 }, /* Scc */
{ op_5ef0_0_comp_ff, 24304, 0x00000002 }, /* Scc */
{ op_5ef8_0_comp_ff, 24312, 0x00000002 }, /* Scc */
{ op_5ef9_0_comp_ff, 24313, 0x00000002 }, /* Scc */
{ NULL, 24314, 0x00000001 }, /* TRAPcc */
{ NULL, 24315, 0x00000001 }, /* TRAPcc */
{ NULL, 24316, 0x00000001 }, /* TRAPcc */
{ op_5fc0_0_comp_ff, 24512, 0x00000000 }, /* Scc */
{ op_5fc8_0_comp_ff, 24520, 0x00000003 }, /* DBcc */
{ op_5fd0_0_comp_ff, 24528, 0x00000000 }, /* Scc */
{ op_5fd8_0_comp_ff, 24536, 0x00000000 }, /* Scc */
{ op_5fe0_0_comp_ff, 24544, 0x00000000 }, /* Scc */
{ op_5fe8_0_comp_ff, 24552, 0x00000002 }, /* Scc */
{ op_5ff0_0_comp_ff, 24560, 0x00000002 }, /* Scc */
{ op_5ff8_0_comp_ff, 24568, 0x00000002 }, /* Scc */
{ op_5ff9_0_comp_ff, 24569, 0x00000002 }, /* Scc */
{ NULL, 24570, 0x00000001 }, /* TRAPcc */
{ NULL, 24571, 0x00000001 }, /* TRAPcc */
{ NULL, 24572, 0x00000001 }, /* TRAPcc */
{ op_6000_0_comp_ff, 24576, 0x00000012 }, /* Bcc */
{ op_6001_0_comp_ff, 24577, 0x00000010 }, /* Bcc */
{ op_60ff_0_comp_ff, 24831, 0x00000012 }, /* Bcc */
{ op_6100_0_comp_ff, 24832, 0x00000012 }, /* BSR */
{ op_6101_0_comp_ff, 24833, 0x00000010 }, /* BSR */
{ op_61ff_0_comp_ff, 25087, 0x00000012 }, /* BSR */
{ op_6200_0_comp_ff, 25088, 0x00000003 }, /* Bcc */
{ op_6201_0_comp_ff, 25089, 0x00000001 }, /* Bcc */
{ op_62ff_0_comp_ff, 25343, 0x00000003 }, /* Bcc */
{ op_6300_0_comp_ff, 25344, 0x00000003 }, /* Bcc */
{ op_6301_0_comp_ff, 25345, 0x00000001 }, /* Bcc */
{ op_63ff_0_comp_ff, 25599, 0x00000003 }, /* Bcc */
{ op_6400_0_comp_ff, 25600, 0x00000003 }, /* Bcc */
{ op_6401_0_comp_ff, 25601, 0x00000001 }, /* Bcc */
{ op_64ff_0_comp_ff, 25855, 0x00000003 }, /* Bcc */
{ op_6500_0_comp_ff, 25856, 0x00000003 }, /* Bcc */
{ op_6501_0_comp_ff, 25857, 0x00000001 }, /* Bcc */
{ op_65ff_0_comp_ff, 26111, 0x00000003 }, /* Bcc */
{ op_6600_0_comp_ff, 26112, 0x00000003 }, /* Bcc */
{ op_6601_0_comp_ff, 26113, 0x00000001 }, /* Bcc */
{ op_66ff_0_comp_ff, 26367, 0x00000003 }, /* Bcc */
{ op_6700_0_comp_ff, 26368, 0x00000003 }, /* Bcc */
{ op_6701_0_comp_ff, 26369, 0x00000001 }, /* Bcc */
{ op_67ff_0_comp_ff, 26623, 0x00000003 }, /* Bcc */
{ op_6800_0_comp_ff, 26624, 0x00000003 }, /* Bcc */
{ op_6801_0_comp_ff, 26625, 0x00000001 }, /* Bcc */
{ op_68ff_0_comp_ff, 26879, 0x00000003 }, /* Bcc */
{ op_6900_0_comp_ff, 26880, 0x00000003 }, /* Bcc */
{ op_6901_0_comp_ff, 26881, 0x00000001 }, /* Bcc */
{ op_69ff_0_comp_ff, 27135, 0x00000003 }, /* Bcc */
{ op_6a00_0_comp_ff, 27136, 0x00000003 }, /* Bcc */
{ op_6a01_0_comp_ff, 27137, 0x00000001 }, /* Bcc */
{ op_6aff_0_comp_ff, 27391, 0x00000003 }, /* Bcc */
{ op_6b00_0_comp_ff, 27392, 0x00000003 }, /* Bcc */
{ op_6b01_0_comp_ff, 27393, 0x00000001 }, /* Bcc */
{ op_6bff_0_comp_ff, 27647, 0x00000003 }, /* Bcc */
{ op_6c00_0_comp_ff, 27648, 0x00000003 }, /* Bcc */
{ op_6c01_0_comp_ff, 27649, 0x00000001 }, /* Bcc */
{ op_6cff_0_comp_ff, 27903, 0x00000003 }, /* Bcc */
{ op_6d00_0_comp_ff, 27904, 0x00000003 }, /* Bcc */
{ op_6d01_0_comp_ff, 27905, 0x00000001 }, /* Bcc */
{ op_6dff_0_comp_ff, 28159, 0x00000003 }, /* Bcc */
{ op_6e00_0_comp_ff, 28160, 0x00000003 }, /* Bcc */
{ op_6e01_0_comp_ff, 28161, 0x00000001 }, /* Bcc */
{ op_6eff_0_comp_ff, 28415, 0x00000003 }, /* Bcc */
{ op_6f00_0_comp_ff, 28416, 0x00000003 }, /* Bcc */
{ op_6f01_0_comp_ff, 28417, 0x00000001 }, /* Bcc */
{ op_6fff_0_comp_ff, 28671, 0x00000003 }, /* Bcc */
{ op_7000_0_comp_ff, 28672, 0x00000000 }, /* MOVE */
{ op_8000_0_comp_ff, 32768, 0x00000000 }, /* OR */
{ op_8010_0_comp_ff, 32784, 0x00000000 }, /* OR */
{ op_8018_0_comp_ff, 32792, 0x00000000 }, /* OR */
{ op_8020_0_comp_ff, 32800, 0x00000000 }, /* OR */
{ op_8028_0_comp_ff, 32808, 0x00000002 }, /* OR */
{ op_8030_0_comp_ff, 32816, 0x00000002 }, /* OR */
{ op_8038_0_comp_ff, 32824, 0x00000002 }, /* OR */
{ op_8039_0_comp_ff, 32825, 0x00000002 }, /* OR */
{ op_803a_0_comp_ff, 32826, 0x00000002 }, /* OR */
{ op_803b_0_comp_ff, 32827, 0x00000002 }, /* OR */
{ op_803c_0_comp_ff, 32828, 0x00000002 }, /* OR */
{ op_8040_0_comp_ff, 32832, 0x00000000 }, /* OR */
{ op_8050_0_comp_ff, 32848, 0x00000000 }, /* OR */
{ op_8058_0_comp_ff, 32856, 0x00000000 }, /* OR */
{ op_8060_0_comp_ff, 32864, 0x00000000 }, /* OR */
{ op_8068_0_comp_ff, 32872, 0x00000002 }, /* OR */
{ op_8070_0_comp_ff, 32880, 0x00000002 }, /* OR */
{ op_8078_0_comp_ff, 32888, 0x00000002 }, /* OR */
{ op_8079_0_comp_ff, 32889, 0x00000002 }, /* OR */
{ op_807a_0_comp_ff, 32890, 0x00000002 }, /* OR */
{ op_807b_0_comp_ff, 32891, 0x00000002 }, /* OR */
{ op_807c_0_comp_ff, 32892, 0x00000002 }, /* OR */
{ op_8080_0_comp_ff, 32896, 0x00000000 }, /* OR */
{ op_8090_0_comp_ff, 32912, 0x00000000 }, /* OR */
{ op_8098_0_comp_ff, 32920, 0x00000000 }, /* OR */
{ op_80a0_0_comp_ff, 32928, 0x00000000 }, /* OR */
{ op_80a8_0_comp_ff, 32936, 0x00000002 }, /* OR */
{ op_80b0_0_comp_ff, 32944, 0x00000002 }, /* OR */
{ op_80b8_0_comp_ff, 32952, 0x00000002 }, /* OR */
{ op_80b9_0_comp_ff, 32953, 0x00000002 }, /* OR */
{ op_80ba_0_comp_ff, 32954, 0x00000002 }, /* OR */
{ op_80bb_0_comp_ff, 32955, 0x00000002 }, /* OR */
{ op_80bc_0_comp_ff, 32956, 0x00000002 }, /* OR */
{ op_80c0_0_comp_ff, 32960, 0x00000000 }, /* DIVU */
{ op_80d0_0_comp_ff, 32976, 0x00000000 }, /* DIVU */
{ op_80d8_0_comp_ff, 32984, 0x00000000 }, /* DIVU */
{ op_80e0_0_comp_ff, 32992, 0x00000000 }, /* DIVU */
{ op_80e8_0_comp_ff, 33000, 0x00000002 }, /* DIVU */
{ op_80f0_0_comp_ff, 33008, 0x00000002 }, /* DIVU */
{ op_80f8_0_comp_ff, 33016, 0x00000002 }, /* DIVU */
{ op_80f9_0_comp_ff, 33017, 0x00000002 }, /* DIVU */
{ op_80fa_0_comp_ff, 33018, 0x00000002 }, /* DIVU */
{ op_80fb_0_comp_ff, 33019, 0x00000002 }, /* DIVU */
{ op_80fc_0_comp_ff, 33020, 0x00000002 }, /* DIVU */
#ifdef CPU_AARCH64
{ op_8100_0_comp_ff, 33024, 0x00000008 }, /* SBCD */
#else
{ NULL, 33024, 0x00000000 }, /* SBCD */
#endif
#ifdef CPU_AARCH64
{ op_8108_0_comp_ff, 33032, 0x00000008 }, /* SBCD */
#else
{ NULL, 33032, 0x00000000 }, /* SBCD */
#endif
{ op_8110_0_comp_ff, 33040, 0x00000000 }, /* OR */
{ op_8118_0_comp_ff, 33048, 0x00000000 }, /* OR */
{ op_8120_0_comp_ff, 33056, 0x00000000 }, /* OR */
{ op_8128_0_comp_ff, 33064, 0x00000002 }, /* OR */
{ op_8130_0_comp_ff, 33072, 0x00000002 }, /* OR */
{ op_8138_0_comp_ff, 33080, 0x00000002 }, /* OR */
{ op_8139_0_comp_ff, 33081, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_8140_0_comp_ff, 33088, 0x00000002 }, /* PACK */
#else
{ NULL, 33088, 0x00000000 }, /* PACK */
#endif
#ifdef CPU_AARCH64
{ op_8148_0_comp_ff, 33096, 0x00000002 }, /* PACK */
#else
{ NULL, 33096, 0x00000000 }, /* PACK */
#endif
{ op_8150_0_comp_ff, 33104, 0x00000000 }, /* OR */
{ op_8158_0_comp_ff, 33112, 0x00000000 }, /* OR */
{ op_8160_0_comp_ff, 33120, 0x00000000 }, /* OR */
{ op_8168_0_comp_ff, 33128, 0x00000002 }, /* OR */
{ op_8170_0_comp_ff, 33136, 0x00000002 }, /* OR */
{ op_8178_0_comp_ff, 33144, 0x00000002 }, /* OR */
{ op_8179_0_comp_ff, 33145, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_8180_0_comp_ff, 33152, 0x00000002 }, /* UNPK */
#else
{ NULL, 33152, 0x00000000 }, /* UNPK */
#endif
#ifdef CPU_AARCH64
{ op_8188_0_comp_ff, 33160, 0x00000002 }, /* UNPK */
#else
{ NULL, 33160, 0x00000000 }, /* UNPK */
#endif
{ op_8190_0_comp_ff, 33168, 0x00000000 }, /* OR */
{ op_8198_0_comp_ff, 33176, 0x00000000 }, /* OR */
{ op_81a0_0_comp_ff, 33184, 0x00000000 }, /* OR */
{ op_81a8_0_comp_ff, 33192, 0x00000002 }, /* OR */
{ op_81b0_0_comp_ff, 33200, 0x00000002 }, /* OR */
{ op_81b8_0_comp_ff, 33208, 0x00000002 }, /* OR */
{ op_81b9_0_comp_ff, 33209, 0x00000002 }, /* OR */
{ op_81c0_0_comp_ff, 33216, 0x00000000 }, /* DIVS */
{ op_81d0_0_comp_ff, 33232, 0x00000000 }, /* DIVS */
{ op_81d8_0_comp_ff, 33240, 0x00000000 }, /* DIVS */
{ op_81e0_0_comp_ff, 33248, 0x00000000 }, /* DIVS */
{ op_81e8_0_comp_ff, 33256, 0x00000002 }, /* DIVS */
{ op_81f0_0_comp_ff, 33264, 0x00000002 }, /* DIVS */
{ op_81f8_0_comp_ff, 33272, 0x00000002 }, /* DIVS */
{ op_81f9_0_comp_ff, 33273, 0x00000002 }, /* DIVS */
{ op_81fa_0_comp_ff, 33274, 0x00000002 }, /* DIVS */
{ op_81fb_0_comp_ff, 33275, 0x00000002 }, /* DIVS */
{ op_81fc_0_comp_ff, 33276, 0x00000002 }, /* DIVS */
{ op_9000_0_comp_ff, 36864, 0x00000000 }, /* SUB */
{ op_9010_0_comp_ff, 36880, 0x00000000 }, /* SUB */
{ op_9018_0_comp_ff, 36888, 0x00000000 }, /* SUB */
{ op_9020_0_comp_ff, 36896, 0x00000000 }, /* SUB */
{ op_9028_0_comp_ff, 36904, 0x00000002 }, /* SUB */
{ op_9030_0_comp_ff, 36912, 0x00000002 }, /* SUB */
{ op_9038_0_comp_ff, 36920, 0x00000002 }, /* SUB */
{ op_9039_0_comp_ff, 36921, 0x00000002 }, /* SUB */
{ op_903a_0_comp_ff, 36922, 0x00000002 }, /* SUB */
{ op_903b_0_comp_ff, 36923, 0x00000002 }, /* SUB */
{ op_903c_0_comp_ff, 36924, 0x00000002 }, /* SUB */
{ op_9040_0_comp_ff, 36928, 0x00000000 }, /* SUB */
{ op_9048_0_comp_ff, 36936, 0x00000000 }, /* SUB */
{ op_9050_0_comp_ff, 36944, 0x00000000 }, /* SUB */
{ op_9058_0_comp_ff, 36952, 0x00000000 }, /* SUB */
{ op_9060_0_comp_ff, 36960, 0x00000000 }, /* SUB */
{ op_9068_0_comp_ff, 36968, 0x00000002 }, /* SUB */
{ op_9070_0_comp_ff, 36976, 0x00000002 }, /* SUB */
{ op_9078_0_comp_ff, 36984, 0x00000002 }, /* SUB */
{ op_9079_0_comp_ff, 36985, 0x00000002 }, /* SUB */
{ op_907a_0_comp_ff, 36986, 0x00000002 }, /* SUB */
{ op_907b_0_comp_ff, 36987, 0x00000002 }, /* SUB */
{ op_907c_0_comp_ff, 36988, 0x00000002 }, /* SUB */
{ op_9080_0_comp_ff, 36992, 0x00000000 }, /* SUB */
{ op_9088_0_comp_ff, 37000, 0x00000000 }, /* SUB */
{ op_9090_0_comp_ff, 37008, 0x00000000 }, /* SUB */
{ op_9098_0_comp_ff, 37016, 0x00000000 }, /* SUB */
{ op_90a0_0_comp_ff, 37024, 0x00000000 }, /* SUB */
{ op_90a8_0_comp_ff, 37032, 0x00000002 }, /* SUB */
{ op_90b0_0_comp_ff, 37040, 0x00000002 }, /* SUB */
{ op_90b8_0_comp_ff, 37048, 0x00000002 }, /* SUB */
{ op_90b9_0_comp_ff, 37049, 0x00000002 }, /* SUB */
{ op_90ba_0_comp_ff, 37050, 0x00000002 }, /* SUB */
{ op_90bb_0_comp_ff, 37051, 0x00000002 }, /* SUB */
{ op_90bc_0_comp_ff, 37052, 0x00000002 }, /* SUB */
{ op_90c0_0_comp_ff, 37056, 0x00000000 }, /* SUBA */
{ op_90c8_0_comp_ff, 37064, 0x00000000 }, /* SUBA */
{ op_90d0_0_comp_ff, 37072, 0x00000000 }, /* SUBA */
{ op_90d8_0_comp_ff, 37080, 0x00000000 }, /* SUBA */
{ op_90e0_0_comp_ff, 37088, 0x00000000 }, /* SUBA */
{ op_90e8_0_comp_ff, 37096, 0x00000002 }, /* SUBA */
{ op_90f0_0_comp_ff, 37104, 0x00000002 }, /* SUBA */
{ op_90f8_0_comp_ff, 37112, 0x00000002 }, /* SUBA */
{ op_90f9_0_comp_ff, 37113, 0x00000002 }, /* SUBA */
{ op_90fa_0_comp_ff, 37114, 0x00000002 }, /* SUBA */
{ op_90fb_0_comp_ff, 37115, 0x00000002 }, /* SUBA */
{ op_90fc_0_comp_ff, 37116, 0x00000002 }, /* SUBA */
{ op_9100_0_comp_ff, 37120, 0x00000008 }, /* SUBX */
{ op_9108_0_comp_ff, 37128, 0x00000008 }, /* SUBX */
{ op_9110_0_comp_ff, 37136, 0x00000000 }, /* SUB */
{ op_9118_0_comp_ff, 37144, 0x00000000 }, /* SUB */
{ op_9120_0_comp_ff, 37152, 0x00000000 }, /* SUB */
{ op_9128_0_comp_ff, 37160, 0x00000002 }, /* SUB */
{ op_9130_0_comp_ff, 37168, 0x00000002 }, /* SUB */
{ op_9138_0_comp_ff, 37176, 0x00000002 }, /* SUB */
{ op_9139_0_comp_ff, 37177, 0x00000002 }, /* SUB */
{ op_9140_0_comp_ff, 37184, 0x00000008 }, /* SUBX */
{ op_9148_0_comp_ff, 37192, 0x00000008 }, /* SUBX */
{ op_9150_0_comp_ff, 37200, 0x00000000 }, /* SUB */
{ op_9158_0_comp_ff, 37208, 0x00000000 }, /* SUB */
{ op_9160_0_comp_ff, 37216, 0x00000000 }, /* SUB */
{ op_9168_0_comp_ff, 37224, 0x00000002 }, /* SUB */
{ op_9170_0_comp_ff, 37232, 0x00000002 }, /* SUB */
{ op_9178_0_comp_ff, 37240, 0x00000002 }, /* SUB */
{ op_9179_0_comp_ff, 37241, 0x00000002 }, /* SUB */
{ op_9180_0_comp_ff, 37248, 0x00000008 }, /* SUBX */
{ op_9188_0_comp_ff, 37256, 0x00000008 }, /* SUBX */
{ op_9190_0_comp_ff, 37264, 0x00000000 }, /* SUB */
{ op_9198_0_comp_ff, 37272, 0x00000000 }, /* SUB */
{ op_91a0_0_comp_ff, 37280, 0x00000000 }, /* SUB */
{ op_91a8_0_comp_ff, 37288, 0x00000002 }, /* SUB */
{ op_91b0_0_comp_ff, 37296, 0x00000002 }, /* SUB */
{ op_91b8_0_comp_ff, 37304, 0x00000002 }, /* SUB */
{ op_91b9_0_comp_ff, 37305, 0x00000002 }, /* SUB */
{ op_91c0_0_comp_ff, 37312, 0x00000000 }, /* SUBA */
{ op_91c8_0_comp_ff, 37320, 0x00000000 }, /* SUBA */
{ op_91d0_0_comp_ff, 37328, 0x00000000 }, /* SUBA */
{ op_91d8_0_comp_ff, 37336, 0x00000000 }, /* SUBA */
{ op_91e0_0_comp_ff, 37344, 0x00000000 }, /* SUBA */
{ op_91e8_0_comp_ff, 37352, 0x00000002 }, /* SUBA */
{ op_91f0_0_comp_ff, 37360, 0x00000002 }, /* SUBA */
{ op_91f8_0_comp_ff, 37368, 0x00000002 }, /* SUBA */
{ op_91f9_0_comp_ff, 37369, 0x00000002 }, /* SUBA */
{ op_91fa_0_comp_ff, 37370, 0x00000002 }, /* SUBA */
{ op_91fb_0_comp_ff, 37371, 0x00000002 }, /* SUBA */
{ op_91fc_0_comp_ff, 37372, 0x00000002 }, /* SUBA */
{ op_b000_0_comp_ff, 45056, 0x00000000 }, /* CMP */
{ op_b010_0_comp_ff, 45072, 0x00000000 }, /* CMP */
{ op_b018_0_comp_ff, 45080, 0x00000000 }, /* CMP */
{ op_b020_0_comp_ff, 45088, 0x00000000 }, /* CMP */
{ op_b028_0_comp_ff, 45096, 0x00000002 }, /* CMP */
{ op_b030_0_comp_ff, 45104, 0x00000002 }, /* CMP */
{ op_b038_0_comp_ff, 45112, 0x00000002 }, /* CMP */
{ op_b039_0_comp_ff, 45113, 0x00000002 }, /* CMP */
{ op_b03a_0_comp_ff, 45114, 0x00000002 }, /* CMP */
{ op_b03b_0_comp_ff, 45115, 0x00000002 }, /* CMP */
{ op_b03c_0_comp_ff, 45116, 0x00000002 }, /* CMP */
{ op_b040_0_comp_ff, 45120, 0x00000000 }, /* CMP */
{ op_b048_0_comp_ff, 45128, 0x00000000 }, /* CMP */
{ op_b050_0_comp_ff, 45136, 0x00000000 }, /* CMP */
{ op_b058_0_comp_ff, 45144, 0x00000000 }, /* CMP */
{ op_b060_0_comp_ff, 45152, 0x00000000 }, /* CMP */
{ op_b068_0_comp_ff, 45160, 0x00000002 }, /* CMP */
{ op_b070_0_comp_ff, 45168, 0x00000002 }, /* CMP */
{ op_b078_0_comp_ff, 45176, 0x00000002 }, /* CMP */
{ op_b079_0_comp_ff, 45177, 0x00000002 }, /* CMP */
{ op_b07a_0_comp_ff, 45178, 0x00000002 }, /* CMP */
{ op_b07b_0_comp_ff, 45179, 0x00000002 }, /* CMP */
{ op_b07c_0_comp_ff, 45180, 0x00000002 }, /* CMP */
{ op_b080_0_comp_ff, 45184, 0x00000000 }, /* CMP */
{ op_b088_0_comp_ff, 45192, 0x00000000 }, /* CMP */
{ op_b090_0_comp_ff, 45200, 0x00000000 }, /* CMP */
{ op_b098_0_comp_ff, 45208, 0x00000000 }, /* CMP */
{ op_b0a0_0_comp_ff, 45216, 0x00000000 }, /* CMP */
{ op_b0a8_0_comp_ff, 45224, 0x00000002 }, /* CMP */
{ op_b0b0_0_comp_ff, 45232, 0x00000002 }, /* CMP */
{ op_b0b8_0_comp_ff, 45240, 0x00000002 }, /* CMP */
{ op_b0b9_0_comp_ff, 45241, 0x00000002 }, /* CMP */
{ op_b0ba_0_comp_ff, 45242, 0x00000002 }, /* CMP */
{ op_b0bb_0_comp_ff, 45243, 0x00000002 }, /* CMP */
{ op_b0bc_0_comp_ff, 45244, 0x00000002 }, /* CMP */
{ op_b0c0_0_comp_ff, 45248, 0x00000000 }, /* CMPA */
{ op_b0c8_0_comp_ff, 45256, 0x00000000 }, /* CMPA */
{ op_b0d0_0_comp_ff, 45264, 0x00000000 }, /* CMPA */
{ op_b0d8_0_comp_ff, 45272, 0x00000000 }, /* CMPA */
{ op_b0e0_0_comp_ff, 45280, 0x00000000 }, /* CMPA */
{ op_b0e8_0_comp_ff, 45288, 0x00000002 }, /* CMPA */
{ op_b0f0_0_comp_ff, 45296, 0x00000002 }, /* CMPA */
{ op_b0f8_0_comp_ff, 45304, 0x00000002 }, /* CMPA */
{ op_b0f9_0_comp_ff, 45305, 0x00000002 }, /* CMPA */
{ op_b0fa_0_comp_ff, 45306, 0x00000002 }, /* CMPA */
{ op_b0fb_0_comp_ff, 45307, 0x00000002 }, /* CMPA */
{ op_b0fc_0_comp_ff, 45308, 0x00000002 }, /* CMPA */
{ op_b100_0_comp_ff, 45312, 0x00000000 }, /* EOR */
{ op_b108_0_comp_ff, 45320, 0x00000000 }, /* CMPM */
{ op_b110_0_comp_ff, 45328, 0x00000000 }, /* EOR */
{ op_b118_0_comp_ff, 45336, 0x00000000 }, /* EOR */
{ op_b120_0_comp_ff, 45344, 0x00000000 }, /* EOR */
{ op_b128_0_comp_ff, 45352, 0x00000002 }, /* EOR */
{ op_b130_0_comp_ff, 45360, 0x00000002 }, /* EOR */
{ op_b138_0_comp_ff, 45368, 0x00000002 }, /* EOR */
{ op_b139_0_comp_ff, 45369, 0x00000002 }, /* EOR */
{ op_b140_0_comp_ff, 45376, 0x00000000 }, /* EOR */
{ op_b148_0_comp_ff, 45384, 0x00000000 }, /* CMPM */
{ op_b150_0_comp_ff, 45392, 0x00000000 }, /* EOR */
{ op_b158_0_comp_ff, 45400, 0x00000000 }, /* EOR */
{ op_b160_0_comp_ff, 45408, 0x00000000 }, /* EOR */
{ op_b168_0_comp_ff, 45416, 0x00000002 }, /* EOR */
{ op_b170_0_comp_ff, 45424, 0x00000002 }, /* EOR */
{ op_b178_0_comp_ff, 45432, 0x00000002 }, /* EOR */
{ op_b179_0_comp_ff, 45433, 0x00000002 }, /* EOR */
{ op_b180_0_comp_ff, 45440, 0x00000000 }, /* EOR */
{ op_b188_0_comp_ff, 45448, 0x00000000 }, /* CMPM */
{ op_b190_0_comp_ff, 45456, 0x00000000 }, /* EOR */
{ op_b198_0_comp_ff, 45464, 0x00000000 }, /* EOR */
{ op_b1a0_0_comp_ff, 45472, 0x00000000 }, /* EOR */
{ op_b1a8_0_comp_ff, 45480, 0x00000002 }, /* EOR */
{ op_b1b0_0_comp_ff, 45488, 0x00000002 }, /* EOR */
{ op_b1b8_0_comp_ff, 45496, 0x00000002 }, /* EOR */
{ op_b1b9_0_comp_ff, 45497, 0x00000002 }, /* EOR */
{ op_b1c0_0_comp_ff, 45504, 0x00000000 }, /* CMPA */
{ op_b1c8_0_comp_ff, 45512, 0x00000000 }, /* CMPA */
{ op_b1d0_0_comp_ff, 45520, 0x00000000 }, /* CMPA */
{ op_b1d8_0_comp_ff, 45528, 0x00000000 }, /* CMPA */
{ op_b1e0_0_comp_ff, 45536, 0x00000000 }, /* CMPA */
{ op_b1e8_0_comp_ff, 45544, 0x00000002 }, /* CMPA */
{ op_b1f0_0_comp_ff, 45552, 0x00000002 }, /* CMPA */
{ op_b1f8_0_comp_ff, 45560, 0x00000002 }, /* CMPA */
{ op_b1f9_0_comp_ff, 45561, 0x00000002 }, /* CMPA */
{ op_b1fa_0_comp_ff, 45562, 0x00000002 }, /* CMPA */
{ op_b1fb_0_comp_ff, 45563, 0x00000002 }, /* CMPA */
{ op_b1fc_0_comp_ff, 45564, 0x00000002 }, /* CMPA */
{ op_c000_0_comp_ff, 49152, 0x00000000 }, /* AND */
{ op_c010_0_comp_ff, 49168, 0x00000000 }, /* AND */
{ op_c018_0_comp_ff, 49176, 0x00000000 }, /* AND */
{ op_c020_0_comp_ff, 49184, 0x00000000 }, /* AND */
{ op_c028_0_comp_ff, 49192, 0x00000002 }, /* AND */
{ op_c030_0_comp_ff, 49200, 0x00000002 }, /* AND */
{ op_c038_0_comp_ff, 49208, 0x00000002 }, /* AND */
{ op_c039_0_comp_ff, 49209, 0x00000002 }, /* AND */
{ op_c03a_0_comp_ff, 49210, 0x00000002 }, /* AND */
{ op_c03b_0_comp_ff, 49211, 0x00000002 }, /* AND */
{ op_c03c_0_comp_ff, 49212, 0x00000002 }, /* AND */
{ op_c040_0_comp_ff, 49216, 0x00000000 }, /* AND */
{ op_c050_0_comp_ff, 49232, 0x00000000 }, /* AND */
{ op_c058_0_comp_ff, 49240, 0x00000000 }, /* AND */
{ op_c060_0_comp_ff, 49248, 0x00000000 }, /* AND */
{ op_c068_0_comp_ff, 49256, 0x00000002 }, /* AND */
{ op_c070_0_comp_ff, 49264, 0x00000002 }, /* AND */
{ op_c078_0_comp_ff, 49272, 0x00000002 }, /* AND */
{ op_c079_0_comp_ff, 49273, 0x00000002 }, /* AND */
{ op_c07a_0_comp_ff, 49274, 0x00000002 }, /* AND */
{ op_c07b_0_comp_ff, 49275, 0x00000002 }, /* AND */
{ op_c07c_0_comp_ff, 49276, 0x00000002 }, /* AND */
{ op_c080_0_comp_ff, 49280, 0x00000000 }, /* AND */
{ op_c090_0_comp_ff, 49296, 0x00000000 }, /* AND */
{ op_c098_0_comp_ff, 49304, 0x00000000 }, /* AND */
{ op_c0a0_0_comp_ff, 49312, 0x00000000 }, /* AND */
{ op_c0a8_0_comp_ff, 49320, 0x00000002 }, /* AND */
{ op_c0b0_0_comp_ff, 49328, 0x00000002 }, /* AND */
{ op_c0b8_0_comp_ff, 49336, 0x00000002 }, /* AND */
{ op_c0b9_0_comp_ff, 49337, 0x00000002 }, /* AND */
{ op_c0ba_0_comp_ff, 49338, 0x00000002 }, /* AND */
{ op_c0bb_0_comp_ff, 49339, 0x00000002 }, /* AND */
{ op_c0bc_0_comp_ff, 49340, 0x00000002 }, /* AND */
{ op_c0c0_0_comp_ff, 49344, 0x00000000 }, /* MULU */
{ op_c0d0_0_comp_ff, 49360, 0x00000000 }, /* MULU */
{ op_c0d8_0_comp_ff, 49368, 0x00000000 }, /* MULU */
{ op_c0e0_0_comp_ff, 49376, 0x00000000 }, /* MULU */
{ op_c0e8_0_comp_ff, 49384, 0x00000002 }, /* MULU */
{ op_c0f0_0_comp_ff, 49392, 0x00000002 }, /* MULU */
{ op_c0f8_0_comp_ff, 49400, 0x00000002 }, /* MULU */
{ op_c0f9_0_comp_ff, 49401, 0x00000002 }, /* MULU */
{ op_c0fa_0_comp_ff, 49402, 0x00000002 }, /* MULU */
{ op_c0fb_0_comp_ff, 49403, 0x00000002 }, /* MULU */
{ op_c0fc_0_comp_ff, 49404, 0x00000002 }, /* MULU */
#ifdef CPU_AARCH64
{ op_c100_0_comp_ff, 49408, 0x00000008 }, /* ABCD */
#else
{ NULL, 49408, 0x00000000 }, /* ABCD */
#endif
#ifdef CPU_AARCH64
{ op_c108_0_comp_ff, 49416, 0x00000008 }, /* ABCD */
#else
{ NULL, 49416, 0x00000000 }, /* ABCD */
#endif
{ op_c110_0_comp_ff, 49424, 0x00000000 }, /* AND */
{ op_c118_0_comp_ff, 49432, 0x00000000 }, /* AND */
{ op_c120_0_comp_ff, 49440, 0x00000000 }, /* AND */
{ op_c128_0_comp_ff, 49448, 0x00000002 }, /* AND */
{ op_c130_0_comp_ff, 49456, 0x00000002 }, /* AND */
{ op_c138_0_comp_ff, 49464, 0x00000002 }, /* AND */
{ op_c139_0_comp_ff, 49465, 0x00000002 }, /* AND */
{ op_c140_0_comp_ff, 49472, 0x00000000 }, /* EXG */
{ op_c148_0_comp_ff, 49480, 0x00000000 }, /* EXG */
{ op_c150_0_comp_ff, 49488, 0x00000000 }, /* AND */
{ op_c158_0_comp_ff, 49496, 0x00000000 }, /* AND */
{ op_c160_0_comp_ff, 49504, 0x00000000 }, /* AND */
{ op_c168_0_comp_ff, 49512, 0x00000002 }, /* AND */
{ op_c170_0_comp_ff, 49520, 0x00000002 }, /* AND */
{ op_c178_0_comp_ff, 49528, 0x00000002 }, /* AND */
{ op_c179_0_comp_ff, 49529, 0x00000002 }, /* AND */
{ op_c188_0_comp_ff, 49544, 0x00000000 }, /* EXG */
{ op_c190_0_comp_ff, 49552, 0x00000000 }, /* AND */
{ op_c198_0_comp_ff, 49560, 0x00000000 }, /* AND */
{ op_c1a0_0_comp_ff, 49568, 0x00000000 }, /* AND */
{ op_c1a8_0_comp_ff, 49576, 0x00000002 }, /* AND */
{ op_c1b0_0_comp_ff, 49584, 0x00000002 }, /* AND */
{ op_c1b8_0_comp_ff, 49592, 0x00000002 }, /* AND */
{ op_c1b9_0_comp_ff, 49593, 0x00000002 }, /* AND */
{ op_c1c0_0_comp_ff, 49600, 0x00000000 }, /* MULS */
{ op_c1d0_0_comp_ff, 49616, 0x00000000 }, /* MULS */
{ op_c1d8_0_comp_ff, 49624, 0x00000000 }, /* MULS */
{ op_c1e0_0_comp_ff, 49632, 0x00000000 }, /* MULS */
{ op_c1e8_0_comp_ff, 49640, 0x00000002 }, /* MULS */
{ op_c1f0_0_comp_ff, 49648, 0x00000002 }, /* MULS */
{ op_c1f8_0_comp_ff, 49656, 0x00000002 }, /* MULS */
{ op_c1f9_0_comp_ff, 49657, 0x00000002 }, /* MULS */
{ op_c1fa_0_comp_ff, 49658, 0x00000002 }, /* MULS */
{ op_c1fb_0_comp_ff, 49659, 0x00000002 }, /* MULS */
{ op_c1fc_0_comp_ff, 49660, 0x00000002 }, /* MULS */
{ op_d000_0_comp_ff, 53248, 0x00000000 }, /* ADD */
{ op_d010_0_comp_ff, 53264, 0x00000000 }, /* ADD */
{ op_d018_0_comp_ff, 53272, 0x00000000 }, /* ADD */
{ op_d020_0_comp_ff, 53280, 0x00000000 }, /* ADD */
{ op_d028_0_comp_ff, 53288, 0x00000002 }, /* ADD */
{ op_d030_0_comp_ff, 53296, 0x00000002 }, /* ADD */
{ op_d038_0_comp_ff, 53304, 0x00000002 }, /* ADD */
{ op_d039_0_comp_ff, 53305, 0x00000002 }, /* ADD */
{ op_d03a_0_comp_ff, 53306, 0x00000002 }, /* ADD */
{ op_d03b_0_comp_ff, 53307, 0x00000002 }, /* ADD */
{ op_d03c_0_comp_ff, 53308, 0x00000002 }, /* ADD */
{ op_d040_0_comp_ff, 53312, 0x00000000 }, /* ADD */
{ op_d048_0_comp_ff, 53320, 0x00000000 }, /* ADD */
{ op_d050_0_comp_ff, 53328, 0x00000000 }, /* ADD */
{ op_d058_0_comp_ff, 53336, 0x00000000 }, /* ADD */
{ op_d060_0_comp_ff, 53344, 0x00000000 }, /* ADD */
{ op_d068_0_comp_ff, 53352, 0x00000002 }, /* ADD */
{ op_d070_0_comp_ff, 53360, 0x00000002 }, /* ADD */
{ op_d078_0_comp_ff, 53368, 0x00000002 }, /* ADD */
{ op_d079_0_comp_ff, 53369, 0x00000002 }, /* ADD */
{ op_d07a_0_comp_ff, 53370, 0x00000002 }, /* ADD */
{ op_d07b_0_comp_ff, 53371, 0x00000002 }, /* ADD */
{ op_d07c_0_comp_ff, 53372, 0x00000002 }, /* ADD */
{ op_d080_0_comp_ff, 53376, 0x00000000 }, /* ADD */
{ op_d088_0_comp_ff, 53384, 0x00000000 }, /* ADD */
{ op_d090_0_comp_ff, 53392, 0x00000000 }, /* ADD */
{ op_d098_0_comp_ff, 53400, 0x00000000 }, /* ADD */
{ op_d0a0_0_comp_ff, 53408, 0x00000000 }, /* ADD */
{ op_d0a8_0_comp_ff, 53416, 0x00000002 }, /* ADD */
{ op_d0b0_0_comp_ff, 53424, 0x00000002 }, /* ADD */
{ op_d0b8_0_comp_ff, 53432, 0x00000002 }, /* ADD */
{ op_d0b9_0_comp_ff, 53433, 0x00000002 }, /* ADD */
{ op_d0ba_0_comp_ff, 53434, 0x00000002 }, /* ADD */
{ op_d0bb_0_comp_ff, 53435, 0x00000002 }, /* ADD */
{ op_d0bc_0_comp_ff, 53436, 0x00000002 }, /* ADD */
{ op_d0c0_0_comp_ff, 53440, 0x00000000 }, /* ADDA */
{ op_d0c8_0_comp_ff, 53448, 0x00000000 }, /* ADDA */
{ op_d0d0_0_comp_ff, 53456, 0x00000000 }, /* ADDA */
{ op_d0d8_0_comp_ff, 53464, 0x00000000 }, /* ADDA */
{ op_d0e0_0_comp_ff, 53472, 0x00000000 }, /* ADDA */
{ op_d0e8_0_comp_ff, 53480, 0x00000002 }, /* ADDA */
{ op_d0f0_0_comp_ff, 53488, 0x00000002 }, /* ADDA */
{ op_d0f8_0_comp_ff, 53496, 0x00000002 }, /* ADDA */
{ op_d0f9_0_comp_ff, 53497, 0x00000002 }, /* ADDA */
{ op_d0fa_0_comp_ff, 53498, 0x00000002 }, /* ADDA */
{ op_d0fb_0_comp_ff, 53499, 0x00000002 }, /* ADDA */
{ op_d0fc_0_comp_ff, 53500, 0x00000002 }, /* ADDA */
{ op_d100_0_comp_ff, 53504, 0x00000008 }, /* ADDX */
{ op_d108_0_comp_ff, 53512, 0x00000008 }, /* ADDX */
{ op_d110_0_comp_ff, 53520, 0x00000000 }, /* ADD */
{ op_d118_0_comp_ff, 53528, 0x00000000 }, /* ADD */
{ op_d120_0_comp_ff, 53536, 0x00000000 }, /* ADD */
{ op_d128_0_comp_ff, 53544, 0x00000002 }, /* ADD */
{ op_d130_0_comp_ff, 53552, 0x00000002 }, /* ADD */
{ op_d138_0_comp_ff, 53560, 0x00000002 }, /* ADD */
{ op_d139_0_comp_ff, 53561, 0x00000002 }, /* ADD */
{ op_d140_0_comp_ff, 53568, 0x00000008 }, /* ADDX */
{ op_d148_0_comp_ff, 53576, 0x00000008 }, /* ADDX */
{ op_d150_0_comp_ff, 53584, 0x00000000 }, /* ADD */
{ op_d158_0_comp_ff, 53592, 0x00000000 }, /* ADD */
{ op_d160_0_comp_ff, 53600, 0x00000000 }, /* ADD */
{ op_d168_0_comp_ff, 53608, 0x00000002 }, /* ADD */
{ op_d170_0_comp_ff, 53616, 0x00000002 }, /* ADD */
{ op_d178_0_comp_ff, 53624, 0x00000002 }, /* ADD */
{ op_d179_0_comp_ff, 53625, 0x00000002 }, /* ADD */
{ op_d180_0_comp_ff, 53632, 0x00000008 }, /* ADDX */
{ op_d188_0_comp_ff, 53640, 0x00000008 }, /* ADDX */
{ op_d190_0_comp_ff, 53648, 0x00000000 }, /* ADD */
{ op_d198_0_comp_ff, 53656, 0x00000000 }, /* ADD */
{ op_d1a0_0_comp_ff, 53664, 0x00000000 }, /* ADD */
{ op_d1a8_0_comp_ff, 53672, 0x00000002 }, /* ADD */
{ op_d1b0_0_comp_ff, 53680, 0x00000002 }, /* ADD */
{ op_d1b8_0_comp_ff, 53688, 0x00000002 }, /* ADD */
{ op_d1b9_0_comp_ff, 53689, 0x00000002 }, /* ADD */
{ op_d1c0_0_comp_ff, 53696, 0x00000000 }, /* ADDA */
{ op_d1c8_0_comp_ff, 53704, 0x00000000 }, /* ADDA */
{ op_d1d0_0_comp_ff, 53712, 0x00000000 }, /* ADDA */
{ op_d1d8_0_comp_ff, 53720, 0x00000000 }, /* ADDA */
{ op_d1e0_0_comp_ff, 53728, 0x00000000 }, /* ADDA */
{ op_d1e8_0_comp_ff, 53736, 0x00000002 }, /* ADDA */
{ op_d1f0_0_comp_ff, 53744, 0x00000002 }, /* ADDA */
{ op_d1f8_0_comp_ff, 53752, 0x00000002 }, /* ADDA */
{ op_d1f9_0_comp_ff, 53753, 0x00000002 }, /* ADDA */
{ op_d1fa_0_comp_ff, 53754, 0x00000002 }, /* ADDA */
{ op_d1fb_0_comp_ff, 53755, 0x00000002 }, /* ADDA */
{ op_d1fc_0_comp_ff, 53756, 0x00000002 }, /* ADDA */
{ op_e000_0_comp_ff, 57344, 0x00000000 }, /* ASR */
{ op_e008_0_comp_ff, 57352, 0x00000000 }, /* LSR */
{ op_e010_0_comp_ff, 57360, 0x00000008 }, /* ROXR */
{ op_e018_0_comp_ff, 57368, 0x00000000 }, /* ROR */
{ op_e020_0_comp_ff, 57376, 0x00000000 }, /* ASR */
{ op_e028_0_comp_ff, 57384, 0x00000000 }, /* LSR */
{ op_e030_0_comp_ff, 57392, 0x00000008 }, /* ROXR */
{ op_e038_0_comp_ff, 57400, 0x00000000 }, /* ROR */
{ op_e040_0_comp_ff, 57408, 0x00000000 }, /* ASR */
{ op_e048_0_comp_ff, 57416, 0x00000000 }, /* LSR */
{ op_e050_0_comp_ff, 57424, 0x00000008 }, /* ROXR */
{ op_e058_0_comp_ff, 57432, 0x00000000 }, /* ROR */
{ op_e060_0_comp_ff, 57440, 0x00000000 }, /* ASR */
{ op_e068_0_comp_ff, 57448, 0x00000000 }, /* LSR */
{ op_e070_0_comp_ff, 57456, 0x00000008 }, /* ROXR */
{ op_e078_0_comp_ff, 57464, 0x00000000 }, /* ROR */
{ op_e080_0_comp_ff, 57472, 0x00000000 }, /* ASR */
{ op_e088_0_comp_ff, 57480, 0x00000000 }, /* LSR */
{ op_e090_0_comp_ff, 57488, 0x00000008 }, /* ROXR */
{ op_e098_0_comp_ff, 57496, 0x00000000 }, /* ROR */
{ op_e0a0_0_comp_ff, 57504, 0x00000000 }, /* ASR */
{ op_e0a8_0_comp_ff, 57512, 0x00000000 }, /* LSR */
{ op_e0b0_0_comp_ff, 57520, 0x00000008 }, /* ROXR */
{ op_e0b8_0_comp_ff, 57528, 0x00000000 }, /* ROR */
{ op_e0d0_0_comp_ff, 57552, 0x00000000 }, /* ASRW */
{ op_e0d8_0_comp_ff, 57560, 0x00000000 }, /* ASRW */
{ op_e0e0_0_comp_ff, 57568, 0x00000000 }, /* ASRW */
{ op_e0e8_0_comp_ff, 57576, 0x00000002 }, /* ASRW */
{ op_e0f0_0_comp_ff, 57584, 0x00000002 }, /* ASRW */
{ op_e0f8_0_comp_ff, 57592, 0x00000002 }, /* ASRW */
{ op_e0f9_0_comp_ff, 57593, 0x00000002 }, /* ASRW */
{ op_e100_0_comp_ff, 57600, 0x00000000 }, /* ASL */
{ op_e108_0_comp_ff, 57608, 0x00000000 }, /* LSL */
{ op_e110_0_comp_ff, 57616, 0x00000008 }, /* ROXL */
{ op_e118_0_comp_ff, 57624, 0x00000000 }, /* ROL */
{ op_e120_0_comp_ff, 57632, 0x00000000 }, /* ASL */
{ op_e128_0_comp_ff, 57640, 0x00000000 }, /* LSL */
{ op_e130_0_comp_ff, 57648, 0x00000008 }, /* ROXL */
{ op_e138_0_comp_ff, 57656, 0x00000000 }, /* ROL */
{ op_e140_0_comp_ff, 57664, 0x00000000 }, /* ASL */
{ op_e148_0_comp_ff, 57672, 0x00000000 }, /* LSL */
{ op_e150_0_comp_ff, 57680, 0x00000008 }, /* ROXL */
{ op_e158_0_comp_ff, 57688, 0x00000000 }, /* ROL */
{ op_e160_0_comp_ff, 57696, 0x00000000 }, /* ASL */
{ op_e168_0_comp_ff, 57704, 0x00000000 }, /* LSL */
{ op_e170_0_comp_ff, 57712, 0x00000008 }, /* ROXL */
{ op_e178_0_comp_ff, 57720, 0x00000000 }, /* ROL */
{ op_e180_0_comp_ff, 57728, 0x00000000 }, /* ASL */
{ op_e188_0_comp_ff, 57736, 0x00000000 }, /* LSL */
{ op_e190_0_comp_ff, 57744, 0x00000008 }, /* ROXL */
{ op_e198_0_comp_ff, 57752, 0x00000000 }, /* ROL */
{ op_e1a0_0_comp_ff, 57760, 0x00000000 }, /* ASL */
{ op_e1a8_0_comp_ff, 57768, 0x00000000 }, /* LSL */
{ op_e1b0_0_comp_ff, 57776, 0x00000008 }, /* ROXL */
{ op_e1b8_0_comp_ff, 57784, 0x00000000 }, /* ROL */
{ op_e1d0_0_comp_ff, 57808, 0x00000000 }, /* ASLW */
{ op_e1d8_0_comp_ff, 57816, 0x00000000 }, /* ASLW */
{ op_e1e0_0_comp_ff, 57824, 0x00000000 }, /* ASLW */
{ op_e1e8_0_comp_ff, 57832, 0x00000002 }, /* ASLW */
{ op_e1f0_0_comp_ff, 57840, 0x00000002 }, /* ASLW */
{ op_e1f8_0_comp_ff, 57848, 0x00000002 }, /* ASLW */
{ op_e1f9_0_comp_ff, 57849, 0x00000002 }, /* ASLW */
{ op_e2d0_0_comp_ff, 58064, 0x00000000 }, /* LSRW */
{ op_e2d8_0_comp_ff, 58072, 0x00000000 }, /* LSRW */
{ op_e2e0_0_comp_ff, 58080, 0x00000000 }, /* LSRW */
{ op_e2e8_0_comp_ff, 58088, 0x00000002 }, /* LSRW */
{ op_e2f0_0_comp_ff, 58096, 0x00000002 }, /* LSRW */
{ op_e2f8_0_comp_ff, 58104, 0x00000002 }, /* LSRW */
{ op_e2f9_0_comp_ff, 58105, 0x00000002 }, /* LSRW */
{ op_e3d0_0_comp_ff, 58320, 0x00000000 }, /* LSLW */
{ op_e3d8_0_comp_ff, 58328, 0x00000000 }, /* LSLW */
{ op_e3e0_0_comp_ff, 58336, 0x00000000 }, /* LSLW */
{ op_e3e8_0_comp_ff, 58344, 0x00000002 }, /* LSLW */
{ op_e3f0_0_comp_ff, 58352, 0x00000002 }, /* LSLW */
{ op_e3f8_0_comp_ff, 58360, 0x00000002 }, /* LSLW */
{ op_e3f9_0_comp_ff, 58361, 0x00000002 }, /* LSLW */
#ifdef CPU_AARCH64
{ op_e4d0_0_comp_ff, 58576, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58576, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4d8_0_comp_ff, 58584, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58584, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4e0_0_comp_ff, 58592, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58592, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4e8_0_comp_ff, 58600, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58600, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f0_0_comp_ff, 58608, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58608, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f8_0_comp_ff, 58616, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58616, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f9_0_comp_ff, 58617, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58617, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e5d0_0_comp_ff, 58832, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58832, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5d8_0_comp_ff, 58840, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58840, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5e0_0_comp_ff, 58848, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58848, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5e8_0_comp_ff, 58856, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58856, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f0_0_comp_ff, 58864, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58864, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f8_0_comp_ff, 58872, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58872, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f9_0_comp_ff, 58873, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58873, 0x0000000a }, /* ROXLW */
#endif
{ op_e6d0_0_comp_ff, 59088, 0x00000000 }, /* RORW */
{ op_e6d8_0_comp_ff, 59096, 0x00000000 }, /* RORW */
{ op_e6e0_0_comp_ff, 59104, 0x00000000 }, /* RORW */
{ op_e6e8_0_comp_ff, 59112, 0x00000002 }, /* RORW */
{ op_e6f0_0_comp_ff, 59120, 0x00000002 }, /* RORW */
{ op_e6f8_0_comp_ff, 59128, 0x00000002 }, /* RORW */
{ op_e6f9_0_comp_ff, 59129, 0x00000002 }, /* RORW */
{ op_e7d0_0_comp_ff, 59344, 0x00000000 }, /* ROLW */
{ op_e7d8_0_comp_ff, 59352, 0x00000000 }, /* ROLW */
{ op_e7e0_0_comp_ff, 59360, 0x00000000 }, /* ROLW */
{ op_e7e8_0_comp_ff, 59368, 0x00000002 }, /* ROLW */
{ op_e7f0_0_comp_ff, 59376, 0x00000002 }, /* ROLW */
{ op_e7f8_0_comp_ff, 59384, 0x00000002 }, /* ROLW */
{ op_e7f9_0_comp_ff, 59385, 0x00000002 }, /* ROLW */
#ifdef CPU_AARCH64
{ op_e8c0_0_comp_ff, 59584, 0x00000002 }, /* BFTST */
#else
{ NULL, 59584, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8d0_0_comp_ff, 59600, 0x00000002 }, /* BFTST */
#else
{ NULL, 59600, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8e8_0_comp_ff, 59624, 0x00000002 }, /* BFTST */
#else
{ NULL, 59624, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f0_0_comp_ff, 59632, 0x00000002 }, /* BFTST */
#else
{ NULL, 59632, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f8_0_comp_ff, 59640, 0x00000002 }, /* BFTST */
#else
{ NULL, 59640, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f9_0_comp_ff, 59641, 0x00000002 }, /* BFTST */
#else
{ NULL, 59641, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8fa_0_comp_ff, 59642, 0x00000002 }, /* BFTST */
#else
{ NULL, 59642, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8fb_0_comp_ff, 59643, 0x00000002 }, /* BFTST */
#else
{ NULL, 59643, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e9c0_0_comp_ff, 59840, 0x00000002 }, /* BFEXTU */
{ op_e9d0_0_comp_ff, 59856, 0x00000002 }, /* BFEXTU */
{ op_e9e8_0_comp_ff, 59880, 0x00000002 }, /* BFEXTU */
{ op_e9f0_0_comp_ff, 59888, 0x00000002 }, /* BFEXTU */
{ op_e9f8_0_comp_ff, 59896, 0x00000002 }, /* BFEXTU */
{ op_e9f9_0_comp_ff, 59897, 0x00000002 }, /* BFEXTU */
{ op_e9fa_0_comp_ff, 59898, 0x00000002 }, /* BFEXTU */
{ op_e9fb_0_comp_ff, 59899, 0x00000002 }, /* BFEXTU */
#else
{ NULL, 59840, 0x00000000 }, /* BFEXTU */
{ NULL, 59856, 0x00000000 }, /* BFEXTU */
{ NULL, 59880, 0x00000000 }, /* BFEXTU */
{ NULL, 59888, 0x00000000 }, /* BFEXTU */
{ NULL, 59896, 0x00000000 }, /* BFEXTU */
{ NULL, 59897, 0x00000000 }, /* BFEXTU */
{ NULL, 59898, 0x00000000 }, /* BFEXTU */
{ NULL, 59899, 0x00000000 }, /* BFEXTU */
#endif
#ifdef CPU_AARCH64
{ op_eac0_0_comp_ff, 60096, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60096, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_ead0_0_comp_ff, 60112, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60112, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eae8_0_comp_ff, 60136, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60136, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf0_0_comp_ff, 60144, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60144, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf8_0_comp_ff, 60152, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60152, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf9_0_comp_ff, 60153, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60153, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_ebc0_0_comp_ff, 60352, 0x00000002 }, /* BFEXTS */
{ op_ebd0_0_comp_ff, 60368, 0x00000002 }, /* BFEXTS */
{ op_ebe8_0_comp_ff, 60392, 0x00000002 }, /* BFEXTS */
{ op_ebf0_0_comp_ff, 60400, 0x00000002 }, /* BFEXTS */
{ op_ebf8_0_comp_ff, 60408, 0x00000002 }, /* BFEXTS */
{ op_ebf9_0_comp_ff, 60409, 0x00000002 }, /* BFEXTS */
{ op_ebfa_0_comp_ff, 60410, 0x00000002 }, /* BFEXTS */
{ op_ebfb_0_comp_ff, 60411, 0x00000002 }, /* BFEXTS */
#else
{ NULL, 60352, 0x00000000 }, /* BFEXTS */
{ NULL, 60368, 0x00000000 }, /* BFEXTS */
{ NULL, 60392, 0x00000000 }, /* BFEXTS */
{ NULL, 60400, 0x00000000 }, /* BFEXTS */
{ NULL, 60408, 0x00000000 }, /* BFEXTS */
{ NULL, 60409, 0x00000000 }, /* BFEXTS */
{ NULL, 60410, 0x00000000 }, /* BFEXTS */
{ NULL, 60411, 0x00000000 }, /* BFEXTS */
#endif
#ifdef CPU_AARCH64
{ op_ecc0_0_comp_ff, 60608, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60608, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecd0_0_comp_ff, 60624, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60624, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ece8_0_comp_ff, 60648, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60648, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf0_0_comp_ff, 60656, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60656, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf8_0_comp_ff, 60664, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60664, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf9_0_comp_ff, 60665, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60665, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_edc0_0_comp_ff, 60864, 0x00000002 }, /* BFFFO */
{ op_edd0_0_comp_ff, 60880, 0x00000002 }, /* BFFFO */
{ op_ede8_0_comp_ff, 60904, 0x00000002 }, /* BFFFO */
{ op_edf0_0_comp_ff, 60912, 0x00000002 }, /* BFFFO */
{ op_edf8_0_comp_ff, 60920, 0x00000002 }, /* BFFFO */
{ op_edf9_0_comp_ff, 60921, 0x00000002 }, /* BFFFO */
{ op_edfa_0_comp_ff, 60922, 0x00000002 }, /* BFFFO */
{ op_edfb_0_comp_ff, 60923, 0x00000002 }, /* BFFFO */
#else
{ NULL, 60864, 0x00000000 }, /* BFFFO */
{ NULL, 60880, 0x00000000 }, /* BFFFO */
{ NULL, 60904, 0x00000000 }, /* BFFFO */
{ NULL, 60912, 0x00000000 }, /* BFFFO */
{ NULL, 60920, 0x00000000 }, /* BFFFO */
{ NULL, 60921, 0x00000000 }, /* BFFFO */
{ NULL, 60922, 0x00000000 }, /* BFFFO */
{ NULL, 60923, 0x00000000 }, /* BFFFO */
#endif
#ifdef CPU_AARCH64
{ op_eec0_0_comp_ff, 61120, 0x00000002 }, /* BFSET */
#else
{ NULL, 61120, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eed0_0_comp_ff, 61136, 0x00000002 }, /* BFSET */
#else
{ NULL, 61136, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eee8_0_comp_ff, 61160, 0x00000002 }, /* BFSET */
#else
{ NULL, 61160, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef0_0_comp_ff, 61168, 0x00000002 }, /* BFSET */
#else
{ NULL, 61168, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef8_0_comp_ff, 61176, 0x00000002 }, /* BFSET */
#else
{ NULL, 61176, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef9_0_comp_ff, 61177, 0x00000002 }, /* BFSET */
#else
{ NULL, 61177, 0x00000000 }, /* BFSET */
#endif
{ op_efc0_0_comp_ff, 61376, 0x00000002 }, /* BFINS */
{ op_efd0_0_comp_ff, 61392, 0x00000002 }, /* BFINS */
{ op_efe8_0_comp_ff, 61416, 0x00000002 }, /* BFINS */
{ op_eff0_0_comp_ff, 61424, 0x00000002 }, /* BFINS */
{ op_eff8_0_comp_ff, 61432, 0x00000002 }, /* BFINS */
{ op_eff9_0_comp_ff, 61433, 0x00000002 }, /* BFINS */
{ NULL, 61440, 0x00000001 }, /* MMUOP030 */
{ NULL, 61448, 0x00000001 }, /* MMUOP030 */
{ NULL, 61456, 0x00000001 }, /* MMUOP030 */
{ NULL, 61464, 0x00000001 }, /* MMUOP030 */
{ NULL, 61472, 0x00000001 }, /* MMUOP030 */
{ NULL, 61480, 0x00000001 }, /* MMUOP030 */
{ NULL, 61488, 0x00000001 }, /* MMUOP030 */
{ NULL, 61496, 0x00000001 }, /* MMUOP030 */
{ NULL, 61497, 0x00000001 }, /* MMUOP030 */
{ op_f200_0_comp_ff, 61952, 0x00000022 }, /* FPP */
{ op_f208_0_comp_ff, 61960, 0x00000022 }, /* FPP */
{ op_f210_0_comp_ff, 61968, 0x00000022 }, /* FPP */
{ op_f218_0_comp_ff, 61976, 0x00000022 }, /* FPP */
{ op_f220_0_comp_ff, 61984, 0x00000022 }, /* FPP */
{ op_f228_0_comp_ff, 61992, 0x00000022 }, /* FPP */
{ op_f230_0_comp_ff, 62000, 0x00000022 }, /* FPP */
{ op_f238_0_comp_ff, 62008, 0x00000022 }, /* FPP */
{ op_f239_0_comp_ff, 62009, 0x00000022 }, /* FPP */
{ op_f23a_0_comp_ff, 62010, 0x00000022 }, /* FPP */
{ op_f23b_0_comp_ff, 62011, 0x00000022 }, /* FPP */
{ op_f23c_0_comp_ff, 62012, 0x00000022 }, /* FPP */
{ op_f240_0_comp_ff, 62016, 0x00000006 }, /* FScc */
{ NULL, 62024, 0x00000021 }, /* FDBcc */
{ op_f250_0_comp_ff, 62032, 0x00000006 }, /* FScc */
{ op_f258_0_comp_ff, 62040, 0x00000006 }, /* FScc */
{ op_f260_0_comp_ff, 62048, 0x00000006 }, /* FScc */
{ op_f268_0_comp_ff, 62056, 0x00000006 }, /* FScc */
{ op_f270_0_comp_ff, 62064, 0x00000006 }, /* FScc */
{ op_f278_0_comp_ff, 62072, 0x00000006 }, /* FScc */
{ op_f279_0_comp_ff, 62073, 0x00000006 }, /* FScc */
{ NULL, 62074, 0x00000021 }, /* FTRAPcc */
{ NULL, 62075, 0x00000021 }, /* FTRAPcc */
{ NULL, 62076, 0x00000021 }, /* FTRAPcc */
{ op_f280_0_comp_ff, 62080, 0x00000005 }, /* FBcc */
{ op_f2c0_0_comp_ff, 62144, 0x00000005 }, /* FBcc */
{ NULL, 62224, 0x00000020 }, /* FSAVE */
{ NULL, 62240, 0x00000020 }, /* FSAVE */
{ NULL, 62248, 0x00000020 }, /* FSAVE */
{ NULL, 62256, 0x00000020 }, /* FSAVE */
{ NULL, 62264, 0x00000020 }, /* FSAVE */
{ NULL, 62265, 0x00000020 }, /* FSAVE */
{ NULL, 62288, 0x00000020 }, /* FRESTORE */
{ NULL, 62296, 0x00000020 }, /* FRESTORE */
{ NULL, 62312, 0x00000020 }, /* FRESTORE */
{ NULL, 62320, 0x00000020 }, /* FRESTORE */
{ NULL, 62328, 0x00000020 }, /* FRESTORE */
{ NULL, 62329, 0x00000020 }, /* FRESTORE */
{ NULL, 62330, 0x00000020 }, /* FRESTORE */
{ NULL, 62331, 0x00000020 }, /* FRESTORE */
{ NULL, 62472, 0x00000001 }, /* CINVL */
{ NULL, 62480, 0x00000001 }, /* CINVP */
{ NULL, 62488, 0x00000001 }, /* CINVA */
{ NULL, 62489, 0x00000001 }, /* CINVA */
{ NULL, 62490, 0x00000001 }, /* CINVA */
{ NULL, 62491, 0x00000001 }, /* CINVA */
{ NULL, 62492, 0x00000001 }, /* CINVA */
{ NULL, 62493, 0x00000001 }, /* CINVA */
{ NULL, 62494, 0x00000001 }, /* CINVA */
{ NULL, 62495, 0x00000001 }, /* CINVA */
{ NULL, 62504, 0x00000001 }, /* CPUSHL */
{ NULL, 62512, 0x00000001 }, /* CPUSHP */
{ NULL, 62520, 0x00000001 }, /* CPUSHA */
{ NULL, 62521, 0x00000001 }, /* CPUSHA */
{ NULL, 62522, 0x00000001 }, /* CPUSHA */
{ NULL, 62523, 0x00000001 }, /* CPUSHA */
{ NULL, 62524, 0x00000001 }, /* CPUSHA */
{ NULL, 62525, 0x00000001 }, /* CPUSHA */
{ NULL, 62526, 0x00000001 }, /* CPUSHA */
{ NULL, 62527, 0x00000001 }, /* CPUSHA */
{ NULL, 62720, 0x00000001 }, /* PFLUSHN */
{ NULL, 62728, 0x00000001 }, /* PFLUSH */
{ NULL, 62736, 0x00000001 }, /* PFLUSHAN */
{ NULL, 62744, 0x00000001 }, /* PFLUSHA */
{ NULL, 62792, 0x00000001 }, /* PTESTW */
{ NULL, 62824, 0x00000001 }, /* PTESTR */
{ op_f600_0_comp_ff, 62976, 0x00000002 }, /* MOVE16 */
{ op_f608_0_comp_ff, 62984, 0x00000002 }, /* MOVE16 */
{ op_f610_0_comp_ff, 62992, 0x00000002 }, /* MOVE16 */
{ op_f618_0_comp_ff, 63000, 0x00000002 }, /* MOVE16 */
{ op_f620_0_comp_ff, 63008, 0x00000002 }, /* MOVE16 */
{ 0, 65536, 0 }};
extern const struct comptbl op_smalltbl_0_comp_nf[] = { { op_0_0_comp_nf, 0, 0x00000002 }, /* OR */
{ op_10_0_comp_nf, 16, 0x00000002 }, /* OR */
{ op_18_0_comp_nf, 24, 0x00000002 }, /* OR */
{ op_20_0_comp_nf, 32, 0x00000002 }, /* OR */
{ op_28_0_comp_nf, 40, 0x00000002 }, /* OR */
{ op_30_0_comp_nf, 48, 0x00000002 }, /* OR */
{ op_38_0_comp_nf, 56, 0x00000002 }, /* OR */
{ op_39_0_comp_nf, 57, 0x00000002 }, /* OR */
{ op_3c_0_comp_nf, 60, 0x00000002 }, /* ORSR */
{ op_40_0_comp_nf, 64, 0x00000002 }, /* OR */
{ op_50_0_comp_nf, 80, 0x00000002 }, /* OR */
{ op_58_0_comp_nf, 88, 0x00000002 }, /* OR */
{ op_60_0_comp_nf, 96, 0x00000002 }, /* OR */
{ op_68_0_comp_nf, 104, 0x00000002 }, /* OR */
{ op_70_0_comp_nf, 112, 0x00000002 }, /* OR */
{ op_78_0_comp_nf, 120, 0x00000002 }, /* OR */
{ op_79_0_comp_nf, 121, 0x00000002 }, /* OR */
{ NULL, 124, 0x00000002 }, /* ORSR */
{ op_80_0_comp_nf, 128, 0x00000002 }, /* OR */
{ op_90_0_comp_nf, 144, 0x00000002 }, /* OR */
{ op_98_0_comp_nf, 152, 0x00000002 }, /* OR */
{ op_a0_0_comp_nf, 160, 0x00000002 }, /* OR */
{ op_a8_0_comp_nf, 168, 0x00000002 }, /* OR */
{ op_b0_0_comp_nf, 176, 0x00000002 }, /* OR */
{ op_b8_0_comp_nf, 184, 0x00000002 }, /* OR */
{ op_b9_0_comp_nf, 185, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_00d0_0_comp_nf, 208, 0x00000003 }, /* CHK2 */
#else
{ NULL, 208, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00e8_0_comp_nf, 232, 0x00000003 }, /* CHK2 */
#else
{ NULL, 232, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f0_0_comp_nf, 240, 0x00000003 }, /* CHK2 */
#else
{ NULL, 240, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f8_0_comp_nf, 248, 0x00000003 }, /* CHK2 */
#else
{ NULL, 248, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00f9_0_comp_nf, 249, 0x00000003 }, /* CHK2 */
#else
{ NULL, 249, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00fa_0_comp_nf, 250, 0x00000003 }, /* CHK2 */
#else
{ NULL, 250, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_00fb_0_comp_nf, 251, 0x00000003 }, /* CHK2 */
#else
{ NULL, 251, 0x00000001 }, /* CHK2 */
#endif
{ op_100_0_comp_nf, 256, 0x00000000 }, /* BTST */
#ifdef CPU_AARCH64
{ op_0108_0_comp_nf, 264, 0x00000003 }, /* MVPMR */
#else
{ NULL, 264, 0x00000001 }, /* MVPMR */
#endif
{ op_110_0_comp_nf, 272, 0x00000000 }, /* BTST */
{ op_118_0_comp_nf, 280, 0x00000000 }, /* BTST */
{ op_120_0_comp_nf, 288, 0x00000000 }, /* BTST */
{ op_128_0_comp_nf, 296, 0x00000002 }, /* BTST */
{ op_130_0_comp_nf, 304, 0x00000002 }, /* BTST */
{ op_138_0_comp_nf, 312, 0x00000002 }, /* BTST */
{ op_139_0_comp_nf, 313, 0x00000002 }, /* BTST */
{ op_13a_0_comp_nf, 314, 0x00000002 }, /* BTST */
{ op_13b_0_comp_nf, 315, 0x00000002 }, /* BTST */
{ op_13c_0_comp_nf, 316, 0x00000002 }, /* BTST */
{ op_140_0_comp_nf, 320, 0x00000000 }, /* BCHG */
#ifdef CPU_AARCH64
{ op_0148_0_comp_nf, 328, 0x00000003 }, /* MVPMR */
#else
{ NULL, 328, 0x00000001 }, /* MVPMR */
#endif
{ op_150_0_comp_nf, 336, 0x00000000 }, /* BCHG */
{ op_158_0_comp_nf, 344, 0x00000000 }, /* BCHG */
{ op_160_0_comp_nf, 352, 0x00000000 }, /* BCHG */
{ op_168_0_comp_nf, 360, 0x00000002 }, /* BCHG */
{ op_170_0_comp_nf, 368, 0x00000002 }, /* BCHG */
{ op_178_0_comp_nf, 376, 0x00000002 }, /* BCHG */
{ op_179_0_comp_nf, 377, 0x00000002 }, /* BCHG */
{ op_180_0_comp_nf, 384, 0x00000000 }, /* BCLR */
#ifdef CPU_AARCH64
{ op_0188_0_comp_nf, 392, 0x00000003 }, /* MVPRM */
#else
{ NULL, 392, 0x00000001 }, /* MVPRM */
#endif
{ op_190_0_comp_nf, 400, 0x00000000 }, /* BCLR */
{ op_198_0_comp_nf, 408, 0x00000000 }, /* BCLR */
{ op_1a0_0_comp_nf, 416, 0x00000000 }, /* BCLR */
{ op_1a8_0_comp_nf, 424, 0x00000002 }, /* BCLR */
{ op_1b0_0_comp_nf, 432, 0x00000002 }, /* BCLR */
{ op_1b8_0_comp_nf, 440, 0x00000002 }, /* BCLR */
{ op_1b9_0_comp_nf, 441, 0x00000002 }, /* BCLR */
{ op_1c0_0_comp_nf, 448, 0x00000000 }, /* BSET */
#ifdef CPU_AARCH64
{ op_01c8_0_comp_nf, 456, 0x00000003 }, /* MVPRM */
#else
{ NULL, 456, 0x00000001 }, /* MVPRM */
#endif
{ op_1d0_0_comp_nf, 464, 0x00000000 }, /* BSET */
{ op_1d8_0_comp_nf, 472, 0x00000000 }, /* BSET */
{ op_1e0_0_comp_nf, 480, 0x00000000 }, /* BSET */
{ op_1e8_0_comp_nf, 488, 0x00000002 }, /* BSET */
{ op_1f0_0_comp_nf, 496, 0x00000002 }, /* BSET */
{ op_1f8_0_comp_nf, 504, 0x00000002 }, /* BSET */
{ op_1f9_0_comp_nf, 505, 0x00000002 }, /* BSET */
{ op_200_0_comp_nf, 512, 0x00000002 }, /* AND */
{ op_210_0_comp_nf, 528, 0x00000002 }, /* AND */
{ op_218_0_comp_nf, 536, 0x00000002 }, /* AND */
{ op_220_0_comp_nf, 544, 0x00000002 }, /* AND */
{ op_228_0_comp_nf, 552, 0x00000002 }, /* AND */
{ op_230_0_comp_nf, 560, 0x00000002 }, /* AND */
{ op_238_0_comp_nf, 568, 0x00000002 }, /* AND */
{ op_239_0_comp_nf, 569, 0x00000002 }, /* AND */
{ op_23c_0_comp_nf, 572, 0x00000002 }, /* ANDSR */
{ op_240_0_comp_nf, 576, 0x00000002 }, /* AND */
{ op_250_0_comp_nf, 592, 0x00000002 }, /* AND */
{ op_258_0_comp_nf, 600, 0x00000002 }, /* AND */
{ op_260_0_comp_nf, 608, 0x00000002 }, /* AND */
{ op_268_0_comp_nf, 616, 0x00000002 }, /* AND */
{ op_270_0_comp_nf, 624, 0x00000002 }, /* AND */
{ op_278_0_comp_nf, 632, 0x00000002 }, /* AND */
{ op_279_0_comp_nf, 633, 0x00000002 }, /* AND */
{ NULL, 636, 0x00000002 }, /* ANDSR */
{ op_280_0_comp_nf, 640, 0x00000002 }, /* AND */
{ op_290_0_comp_nf, 656, 0x00000002 }, /* AND */
{ op_298_0_comp_nf, 664, 0x00000002 }, /* AND */
{ op_2a0_0_comp_nf, 672, 0x00000002 }, /* AND */
{ op_2a8_0_comp_nf, 680, 0x00000002 }, /* AND */
{ op_2b0_0_comp_nf, 688, 0x00000002 }, /* AND */
{ op_2b8_0_comp_nf, 696, 0x00000002 }, /* AND */
{ op_2b9_0_comp_nf, 697, 0x00000002 }, /* AND */
#ifdef CPU_AARCH64
{ op_02d0_0_comp_nf, 720, 0x00000003 }, /* CHK2 */
#else
{ NULL, 720, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02e8_0_comp_nf, 744, 0x00000003 }, /* CHK2 */
#else
{ NULL, 744, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f0_0_comp_nf, 752, 0x00000003 }, /* CHK2 */
#else
{ NULL, 752, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f8_0_comp_nf, 760, 0x00000003 }, /* CHK2 */
#else
{ NULL, 760, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02f9_0_comp_nf, 761, 0x00000003 }, /* CHK2 */
#else
{ NULL, 761, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02fa_0_comp_nf, 762, 0x00000003 }, /* CHK2 */
#else
{ NULL, 762, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_02fb_0_comp_nf, 763, 0x00000003 }, /* CHK2 */
#else
{ NULL, 763, 0x00000001 }, /* CHK2 */
#endif
{ op_400_0_comp_nf, 1024, 0x00000002 }, /* SUB */
{ op_410_0_comp_nf, 1040, 0x00000002 }, /* SUB */
{ op_418_0_comp_nf, 1048, 0x00000002 }, /* SUB */
{ op_420_0_comp_nf, 1056, 0x00000002 }, /* SUB */
{ op_428_0_comp_nf, 1064, 0x00000002 }, /* SUB */
{ op_430_0_comp_nf, 1072, 0x00000002 }, /* SUB */
{ op_438_0_comp_nf, 1080, 0x00000002 }, /* SUB */
{ op_439_0_comp_nf, 1081, 0x00000002 }, /* SUB */
{ op_440_0_comp_nf, 1088, 0x00000002 }, /* SUB */
{ op_450_0_comp_nf, 1104, 0x00000002 }, /* SUB */
{ op_458_0_comp_nf, 1112, 0x00000002 }, /* SUB */
{ op_460_0_comp_nf, 1120, 0x00000002 }, /* SUB */
{ op_468_0_comp_nf, 1128, 0x00000002 }, /* SUB */
{ op_470_0_comp_nf, 1136, 0x00000002 }, /* SUB */
{ op_478_0_comp_nf, 1144, 0x00000002 }, /* SUB */
{ op_479_0_comp_nf, 1145, 0x00000002 }, /* SUB */
{ op_480_0_comp_nf, 1152, 0x00000002 }, /* SUB */
{ op_490_0_comp_nf, 1168, 0x00000002 }, /* SUB */
{ op_498_0_comp_nf, 1176, 0x00000002 }, /* SUB */
{ op_4a0_0_comp_nf, 1184, 0x00000002 }, /* SUB */
{ op_4a8_0_comp_nf, 1192, 0x00000002 }, /* SUB */
{ op_4b0_0_comp_nf, 1200, 0x00000002 }, /* SUB */
{ op_4b8_0_comp_nf, 1208, 0x00000002 }, /* SUB */
{ op_4b9_0_comp_nf, 1209, 0x00000002 }, /* SUB */
#ifdef CPU_AARCH64
{ op_04d0_0_comp_nf, 1232, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1232, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04e8_0_comp_nf, 1256, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1256, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f0_0_comp_nf, 1264, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1264, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f8_0_comp_nf, 1272, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1272, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04f9_0_comp_nf, 1273, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1273, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04fa_0_comp_nf, 1274, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1274, 0x00000001 }, /* CHK2 */
#endif
#ifdef CPU_AARCH64
{ op_04fb_0_comp_nf, 1275, 0x00000003 }, /* CHK2 */
#else
{ NULL, 1275, 0x00000001 }, /* CHK2 */
#endif
{ op_600_0_comp_nf, 1536, 0x00000002 }, /* ADD */
{ op_610_0_comp_nf, 1552, 0x00000002 }, /* ADD */
{ op_618_0_comp_nf, 1560, 0x00000002 }, /* ADD */
{ op_620_0_comp_nf, 1568, 0x00000002 }, /* ADD */
{ op_628_0_comp_nf, 1576, 0x00000002 }, /* ADD */
{ op_630_0_comp_nf, 1584, 0x00000002 }, /* ADD */
{ op_638_0_comp_nf, 1592, 0x00000002 }, /* ADD */
{ op_639_0_comp_nf, 1593, 0x00000002 }, /* ADD */
{ op_640_0_comp_nf, 1600, 0x00000002 }, /* ADD */
{ op_650_0_comp_nf, 1616, 0x00000002 }, /* ADD */
{ op_658_0_comp_nf, 1624, 0x00000002 }, /* ADD */
{ op_660_0_comp_nf, 1632, 0x00000002 }, /* ADD */
{ op_668_0_comp_nf, 1640, 0x00000002 }, /* ADD */
{ op_670_0_comp_nf, 1648, 0x00000002 }, /* ADD */
{ op_678_0_comp_nf, 1656, 0x00000002 }, /* ADD */
{ op_679_0_comp_nf, 1657, 0x00000002 }, /* ADD */
{ op_680_0_comp_nf, 1664, 0x00000002 }, /* ADD */
{ op_690_0_comp_nf, 1680, 0x00000002 }, /* ADD */
{ op_698_0_comp_nf, 1688, 0x00000002 }, /* ADD */
{ op_6a0_0_comp_nf, 1696, 0x00000002 }, /* ADD */
{ op_6a8_0_comp_nf, 1704, 0x00000002 }, /* ADD */
{ op_6b0_0_comp_nf, 1712, 0x00000002 }, /* ADD */
{ op_6b8_0_comp_nf, 1720, 0x00000002 }, /* ADD */
{ op_6b9_0_comp_nf, 1721, 0x00000002 }, /* ADD */
{ NULL, 1728, 0x00000001 }, /* RTM */
{ NULL, 1736, 0x00000001 }, /* RTM */
{ NULL, 1744, 0x00000001 }, /* CALLM */
{ NULL, 1768, 0x00000001 }, /* CALLM */
{ NULL, 1776, 0x00000001 }, /* CALLM */
{ NULL, 1784, 0x00000001 }, /* CALLM */
{ NULL, 1785, 0x00000001 }, /* CALLM */
{ NULL, 1786, 0x00000001 }, /* CALLM */
{ NULL, 1787, 0x00000001 }, /* CALLM */
{ op_800_0_comp_nf, 2048, 0x00000002 }, /* BTST */
{ op_810_0_comp_nf, 2064, 0x00000002 }, /* BTST */
{ op_818_0_comp_nf, 2072, 0x00000002 }, /* BTST */
{ op_820_0_comp_nf, 2080, 0x00000002 }, /* BTST */
{ op_828_0_comp_nf, 2088, 0x00000002 }, /* BTST */
{ op_830_0_comp_nf, 2096, 0x00000002 }, /* BTST */
{ op_838_0_comp_nf, 2104, 0x00000002 }, /* BTST */
{ op_839_0_comp_nf, 2105, 0x00000002 }, /* BTST */
{ op_83a_0_comp_nf, 2106, 0x00000002 }, /* BTST */
{ op_83b_0_comp_nf, 2107, 0x00000002 }, /* BTST */
{ op_840_0_comp_nf, 2112, 0x00000002 }, /* BCHG */
{ op_850_0_comp_nf, 2128, 0x00000002 }, /* BCHG */
{ op_858_0_comp_nf, 2136, 0x00000002 }, /* BCHG */
{ op_860_0_comp_nf, 2144, 0x00000002 }, /* BCHG */
{ op_868_0_comp_nf, 2152, 0x00000002 }, /* BCHG */
{ op_870_0_comp_nf, 2160, 0x00000002 }, /* BCHG */
{ op_878_0_comp_nf, 2168, 0x00000002 }, /* BCHG */
{ op_879_0_comp_nf, 2169, 0x00000002 }, /* BCHG */
{ op_880_0_comp_nf, 2176, 0x00000002 }, /* BCLR */
{ op_890_0_comp_nf, 2192, 0x00000002 }, /* BCLR */
{ op_898_0_comp_nf, 2200, 0x00000002 }, /* BCLR */
{ op_8a0_0_comp_nf, 2208, 0x00000002 }, /* BCLR */
{ op_8a8_0_comp_nf, 2216, 0x00000002 }, /* BCLR */
{ op_8b0_0_comp_nf, 2224, 0x00000002 }, /* BCLR */
{ op_8b8_0_comp_nf, 2232, 0x00000002 }, /* BCLR */
{ op_8b9_0_comp_nf, 2233, 0x00000002 }, /* BCLR */
{ op_8c0_0_comp_nf, 2240, 0x00000002 }, /* BSET */
{ op_8d0_0_comp_nf, 2256, 0x00000002 }, /* BSET */
{ op_8d8_0_comp_nf, 2264, 0x00000002 }, /* BSET */
{ op_8e0_0_comp_nf, 2272, 0x00000002 }, /* BSET */
{ op_8e8_0_comp_nf, 2280, 0x00000002 }, /* BSET */
{ op_8f0_0_comp_nf, 2288, 0x00000002 }, /* BSET */
{ op_8f8_0_comp_nf, 2296, 0x00000002 }, /* BSET */
{ op_8f9_0_comp_nf, 2297, 0x00000002 }, /* BSET */
{ op_a00_0_comp_nf, 2560, 0x00000002 }, /* EOR */
{ op_a10_0_comp_nf, 2576, 0x00000002 }, /* EOR */
{ op_a18_0_comp_nf, 2584, 0x00000002 }, /* EOR */
{ op_a20_0_comp_nf, 2592, 0x00000002 }, /* EOR */
{ op_a28_0_comp_nf, 2600, 0x00000002 }, /* EOR */
{ op_a30_0_comp_nf, 2608, 0x00000002 }, /* EOR */
{ op_a38_0_comp_nf, 2616, 0x00000002 }, /* EOR */
{ op_a39_0_comp_nf, 2617, 0x00000002 }, /* EOR */
{ op_a3c_0_comp_nf, 2620, 0x00000002 }, /* EORSR */
{ op_a40_0_comp_nf, 2624, 0x00000002 }, /* EOR */
{ op_a50_0_comp_nf, 2640, 0x00000002 }, /* EOR */
{ op_a58_0_comp_nf, 2648, 0x00000002 }, /* EOR */
{ op_a60_0_comp_nf, 2656, 0x00000002 }, /* EOR */
{ op_a68_0_comp_nf, 2664, 0x00000002 }, /* EOR */
{ op_a70_0_comp_nf, 2672, 0x00000002 }, /* EOR */
{ op_a78_0_comp_nf, 2680, 0x00000002 }, /* EOR */
{ op_a79_0_comp_nf, 2681, 0x00000002 }, /* EOR */
{ NULL, 2684, 0x00000002 }, /* EORSR */
{ op_a80_0_comp_nf, 2688, 0x00000002 }, /* EOR */
{ op_a90_0_comp_nf, 2704, 0x00000002 }, /* EOR */
{ op_a98_0_comp_nf, 2712, 0x00000002 }, /* EOR */
{ op_aa0_0_comp_nf, 2720, 0x00000002 }, /* EOR */
{ op_aa8_0_comp_nf, 2728, 0x00000002 }, /* EOR */
{ op_ab0_0_comp_nf, 2736, 0x00000002 }, /* EOR */
{ op_ab8_0_comp_nf, 2744, 0x00000002 }, /* EOR */
{ op_ab9_0_comp_nf, 2745, 0x00000002 }, /* EOR */
#ifdef CPU_AARCH64
{ op_0ad0_0_comp_nf, 2768, 0x00000002 }, /* CAS */
#else
{ NULL, 2768, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ad8_0_comp_nf, 2776, 0x00000002 }, /* CAS */
#else
{ NULL, 2776, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ae0_0_comp_nf, 2784, 0x00000002 }, /* CAS */
#else
{ NULL, 2784, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ae8_0_comp_nf, 2792, 0x00000002 }, /* CAS */
#else
{ NULL, 2792, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af0_0_comp_nf, 2800, 0x00000002 }, /* CAS */
#else
{ NULL, 2800, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af8_0_comp_nf, 2808, 0x00000002 }, /* CAS */
#else
{ NULL, 2808, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0af9_0_comp_nf, 2809, 0x00000002 }, /* CAS */
#else
{ NULL, 2809, 0x00000000 }, /* CAS */
#endif
{ op_c00_0_comp_nf, 3072, 0x00000002 }, /* CMP */
{ op_c10_0_comp_nf, 3088, 0x00000002 }, /* CMP */
{ op_c18_0_comp_nf, 3096, 0x00000002 }, /* CMP */
{ op_c20_0_comp_nf, 3104, 0x00000002 }, /* CMP */
{ op_c28_0_comp_nf, 3112, 0x00000002 }, /* CMP */
{ op_c30_0_comp_nf, 3120, 0x00000002 }, /* CMP */
{ op_c38_0_comp_nf, 3128, 0x00000002 }, /* CMP */
{ op_c39_0_comp_nf, 3129, 0x00000002 }, /* CMP */
{ op_c3a_0_comp_nf, 3130, 0x00000002 }, /* CMP */
{ op_c3b_0_comp_nf, 3131, 0x00000002 }, /* CMP */
{ op_c40_0_comp_nf, 3136, 0x00000002 }, /* CMP */
{ op_c50_0_comp_nf, 3152, 0x00000002 }, /* CMP */
{ op_c58_0_comp_nf, 3160, 0x00000002 }, /* CMP */
{ op_c60_0_comp_nf, 3168, 0x00000002 }, /* CMP */
{ op_c68_0_comp_nf, 3176, 0x00000002 }, /* CMP */
{ op_c70_0_comp_nf, 3184, 0x00000002 }, /* CMP */
{ op_c78_0_comp_nf, 3192, 0x00000002 }, /* CMP */
{ op_c79_0_comp_nf, 3193, 0x00000002 }, /* CMP */
{ op_c7a_0_comp_nf, 3194, 0x00000002 }, /* CMP */
{ op_c7b_0_comp_nf, 3195, 0x00000002 }, /* CMP */
{ op_c80_0_comp_nf, 3200, 0x00000002 }, /* CMP */
{ op_c90_0_comp_nf, 3216, 0x00000002 }, /* CMP */
{ op_c98_0_comp_nf, 3224, 0x00000002 }, /* CMP */
{ op_ca0_0_comp_nf, 3232, 0x00000002 }, /* CMP */
{ op_ca8_0_comp_nf, 3240, 0x00000002 }, /* CMP */
{ op_cb0_0_comp_nf, 3248, 0x00000002 }, /* CMP */
{ op_cb8_0_comp_nf, 3256, 0x00000002 }, /* CMP */
{ op_cb9_0_comp_nf, 3257, 0x00000002 }, /* CMP */
{ op_cba_0_comp_nf, 3258, 0x00000002 }, /* CMP */
{ op_cbb_0_comp_nf, 3259, 0x00000002 }, /* CMP */
#ifdef CPU_AARCH64
{ op_0cd0_0_comp_nf, 3280, 0x00000002 }, /* CAS */
#else
{ NULL, 3280, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cd8_0_comp_nf, 3288, 0x00000002 }, /* CAS */
#else
{ NULL, 3288, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ce0_0_comp_nf, 3296, 0x00000002 }, /* CAS */
#else
{ NULL, 3296, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ce8_0_comp_nf, 3304, 0x00000002 }, /* CAS */
#else
{ NULL, 3304, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf0_0_comp_nf, 3312, 0x00000002 }, /* CAS */
#else
{ NULL, 3312, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf8_0_comp_nf, 3320, 0x00000002 }, /* CAS */
#else
{ NULL, 3320, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cf9_0_comp_nf, 3321, 0x00000002 }, /* CAS */
#else
{ NULL, 3321, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0cfc_0_comp_nf, 3324, 0x00000002 }, /* CAS2 */
#else
{ NULL, 3324, 0x00000000 }, /* CAS2 */
#endif
{ NULL, 3600, 0x00000001 }, /* MOVES */
{ NULL, 3608, 0x00000001 }, /* MOVES */
{ NULL, 3616, 0x00000001 }, /* MOVES */
{ NULL, 3624, 0x00000001 }, /* MOVES */
{ NULL, 3632, 0x00000001 }, /* MOVES */
{ NULL, 3640, 0x00000001 }, /* MOVES */
{ NULL, 3641, 0x00000001 }, /* MOVES */
{ NULL, 3664, 0x00000001 }, /* MOVES */
{ NULL, 3672, 0x00000001 }, /* MOVES */
{ NULL, 3680, 0x00000001 }, /* MOVES */
{ NULL, 3688, 0x00000001 }, /* MOVES */
{ NULL, 3696, 0x00000001 }, /* MOVES */
{ NULL, 3704, 0x00000001 }, /* MOVES */
{ NULL, 3705, 0x00000001 }, /* MOVES */
{ NULL, 3728, 0x00000001 }, /* MOVES */
{ NULL, 3736, 0x00000001 }, /* MOVES */
{ NULL, 3744, 0x00000001 }, /* MOVES */
{ NULL, 3752, 0x00000001 }, /* MOVES */
{ NULL, 3760, 0x00000001 }, /* MOVES */
{ NULL, 3768, 0x00000001 }, /* MOVES */
{ NULL, 3769, 0x00000001 }, /* MOVES */
#ifdef CPU_AARCH64
{ op_0ed0_0_comp_nf, 3792, 0x00000002 }, /* CAS */
#else
{ NULL, 3792, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ed8_0_comp_nf, 3800, 0x00000002 }, /* CAS */
#else
{ NULL, 3800, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ee0_0_comp_nf, 3808, 0x00000002 }, /* CAS */
#else
{ NULL, 3808, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ee8_0_comp_nf, 3816, 0x00000002 }, /* CAS */
#else
{ NULL, 3816, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef0_0_comp_nf, 3824, 0x00000002 }, /* CAS */
#else
{ NULL, 3824, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef8_0_comp_nf, 3832, 0x00000002 }, /* CAS */
#else
{ NULL, 3832, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0ef9_0_comp_nf, 3833, 0x00000002 }, /* CAS */
#else
{ NULL, 3833, 0x00000000 }, /* CAS */
#endif
#ifdef CPU_AARCH64
{ op_0efc_0_comp_nf, 3836, 0x00000002 }, /* CAS2 */
#else
{ NULL, 3836, 0x00000000 }, /* CAS2 */
#endif
{ op_1000_0_comp_nf, 4096, 0x00000000 }, /* MOVE */
{ op_1010_0_comp_nf, 4112, 0x00000000 }, /* MOVE */
{ op_1018_0_comp_nf, 4120, 0x00000000 }, /* MOVE */
{ op_1020_0_comp_nf, 4128, 0x00000000 }, /* MOVE */
{ op_1028_0_comp_nf, 4136, 0x00000002 }, /* MOVE */
{ op_1030_0_comp_nf, 4144, 0x00000002 }, /* MOVE */
{ op_1038_0_comp_nf, 4152, 0x00000002 }, /* MOVE */
{ op_1039_0_comp_nf, 4153, 0x00000002 }, /* MOVE */
{ op_103a_0_comp_nf, 4154, 0x00000002 }, /* MOVE */
{ op_103b_0_comp_nf, 4155, 0x00000002 }, /* MOVE */
{ op_103c_0_comp_nf, 4156, 0x00000002 }, /* MOVE */
{ op_1080_0_comp_nf, 4224, 0x00000000 }, /* MOVE */
{ op_1090_0_comp_nf, 4240, 0x00000000 }, /* MOVE */
{ op_1098_0_comp_nf, 4248, 0x00000000 }, /* MOVE */
{ op_10a0_0_comp_nf, 4256, 0x00000000 }, /* MOVE */
{ op_10a8_0_comp_nf, 4264, 0x00000002 }, /* MOVE */
{ op_10b0_0_comp_nf, 4272, 0x00000002 }, /* MOVE */
{ op_10b8_0_comp_nf, 4280, 0x00000002 }, /* MOVE */
{ op_10b9_0_comp_nf, 4281, 0x00000002 }, /* MOVE */
{ op_10ba_0_comp_nf, 4282, 0x00000002 }, /* MOVE */
{ op_10bb_0_comp_nf, 4283, 0x00000002 }, /* MOVE */
{ op_10bc_0_comp_nf, 4284, 0x00000002 }, /* MOVE */
{ op_10c0_0_comp_nf, 4288, 0x00000000 }, /* MOVE */
{ op_10d0_0_comp_nf, 4304, 0x00000000 }, /* MOVE */
{ op_10d8_0_comp_nf, 4312, 0x00000000 }, /* MOVE */
{ op_10e0_0_comp_nf, 4320, 0x00000000 }, /* MOVE */
{ op_10e8_0_comp_nf, 4328, 0x00000002 }, /* MOVE */
{ op_10f0_0_comp_nf, 4336, 0x00000002 }, /* MOVE */
{ op_10f8_0_comp_nf, 4344, 0x00000002 }, /* MOVE */
{ op_10f9_0_comp_nf, 4345, 0x00000002 }, /* MOVE */
{ op_10fa_0_comp_nf, 4346, 0x00000002 }, /* MOVE */
{ op_10fb_0_comp_nf, 4347, 0x00000002 }, /* MOVE */
{ op_10fc_0_comp_nf, 4348, 0x00000002 }, /* MOVE */
{ op_1100_0_comp_nf, 4352, 0x00000000 }, /* MOVE */
{ op_1110_0_comp_nf, 4368, 0x00000000 }, /* MOVE */
{ op_1118_0_comp_nf, 4376, 0x00000000 }, /* MOVE */
{ op_1120_0_comp_nf, 4384, 0x00000000 }, /* MOVE */
{ op_1128_0_comp_nf, 4392, 0x00000002 }, /* MOVE */
{ op_1130_0_comp_nf, 4400, 0x00000002 }, /* MOVE */
{ op_1138_0_comp_nf, 4408, 0x00000002 }, /* MOVE */
{ op_1139_0_comp_nf, 4409, 0x00000002 }, /* MOVE */
{ op_113a_0_comp_nf, 4410, 0x00000002 }, /* MOVE */
{ op_113b_0_comp_nf, 4411, 0x00000002 }, /* MOVE */
{ op_113c_0_comp_nf, 4412, 0x00000002 }, /* MOVE */
{ op_1140_0_comp_nf, 4416, 0x00000002 }, /* MOVE */
{ op_1150_0_comp_nf, 4432, 0x00000002 }, /* MOVE */
{ op_1158_0_comp_nf, 4440, 0x00000002 }, /* MOVE */
{ op_1160_0_comp_nf, 4448, 0x00000002 }, /* MOVE */
{ op_1168_0_comp_nf, 4456, 0x00000002 }, /* MOVE */
{ op_1170_0_comp_nf, 4464, 0x00000002 }, /* MOVE */
{ op_1178_0_comp_nf, 4472, 0x00000002 }, /* MOVE */
{ op_1179_0_comp_nf, 4473, 0x00000002 }, /* MOVE */
{ op_117a_0_comp_nf, 4474, 0x00000002 }, /* MOVE */
{ op_117b_0_comp_nf, 4475, 0x00000002 }, /* MOVE */
{ op_117c_0_comp_nf, 4476, 0x00000002 }, /* MOVE */
{ op_1180_0_comp_nf, 4480, 0x00000002 }, /* MOVE */
{ op_1190_0_comp_nf, 4496, 0x00000002 }, /* MOVE */
{ op_1198_0_comp_nf, 4504, 0x00000002 }, /* MOVE */
{ op_11a0_0_comp_nf, 4512, 0x00000002 }, /* MOVE */
{ op_11a8_0_comp_nf, 4520, 0x00000002 }, /* MOVE */
{ op_11b0_0_comp_nf, 4528, 0x00000002 }, /* MOVE */
{ op_11b8_0_comp_nf, 4536, 0x00000002 }, /* MOVE */
{ op_11b9_0_comp_nf, 4537, 0x00000002 }, /* MOVE */
{ op_11ba_0_comp_nf, 4538, 0x00000002 }, /* MOVE */
{ op_11bb_0_comp_nf, 4539, 0x00000002 }, /* MOVE */
{ op_11bc_0_comp_nf, 4540, 0x00000002 }, /* MOVE */
{ op_11c0_0_comp_nf, 4544, 0x00000002 }, /* MOVE */
{ op_11d0_0_comp_nf, 4560, 0x00000002 }, /* MOVE */
{ op_11d8_0_comp_nf, 4568, 0x00000002 }, /* MOVE */
{ op_11e0_0_comp_nf, 4576, 0x00000002 }, /* MOVE */
{ op_11e8_0_comp_nf, 4584, 0x00000002 }, /* MOVE */
{ op_11f0_0_comp_nf, 4592, 0x00000002 }, /* MOVE */
{ op_11f8_0_comp_nf, 4600, 0x00000002 }, /* MOVE */
{ op_11f9_0_comp_nf, 4601, 0x00000002 }, /* MOVE */
{ op_11fa_0_comp_nf, 4602, 0x00000002 }, /* MOVE */
{ op_11fb_0_comp_nf, 4603, 0x00000002 }, /* MOVE */
{ op_11fc_0_comp_nf, 4604, 0x00000002 }, /* MOVE */
{ op_13c0_0_comp_nf, 5056, 0x00000002 }, /* MOVE */
{ op_13d0_0_comp_nf, 5072, 0x00000002 }, /* MOVE */
{ op_13d8_0_comp_nf, 5080, 0x00000002 }, /* MOVE */
{ op_13e0_0_comp_nf, 5088, 0x00000002 }, /* MOVE */
{ op_13e8_0_comp_nf, 5096, 0x00000002 }, /* MOVE */
{ op_13f0_0_comp_nf, 5104, 0x00000002 }, /* MOVE */
{ op_13f8_0_comp_nf, 5112, 0x00000002 }, /* MOVE */
{ op_13f9_0_comp_nf, 5113, 0x00000002 }, /* MOVE */
{ op_13fa_0_comp_nf, 5114, 0x00000002 }, /* MOVE */
{ op_13fb_0_comp_nf, 5115, 0x00000002 }, /* MOVE */
{ op_13fc_0_comp_nf, 5116, 0x00000002 }, /* MOVE */
{ op_2000_0_comp_nf, 8192, 0x00000000 }, /* MOVE */
{ op_2008_0_comp_nf, 8200, 0x00000000 }, /* MOVE */
{ op_2010_0_comp_nf, 8208, 0x00000000 }, /* MOVE */
{ op_2018_0_comp_nf, 8216, 0x00000000 }, /* MOVE */
{ op_2020_0_comp_nf, 8224, 0x00000000 }, /* MOVE */
{ op_2028_0_comp_nf, 8232, 0x00000002 }, /* MOVE */
{ op_2030_0_comp_nf, 8240, 0x00000002 }, /* MOVE */
{ op_2038_0_comp_nf, 8248, 0x00000002 }, /* MOVE */
{ op_2039_0_comp_nf, 8249, 0x00000002 }, /* MOVE */
{ op_203a_0_comp_nf, 8250, 0x00000002 }, /* MOVE */
{ op_203b_0_comp_nf, 8251, 0x00000002 }, /* MOVE */
{ op_203c_0_comp_nf, 8252, 0x00000002 }, /* MOVE */
{ op_2040_0_comp_nf, 8256, 0x00000000 }, /* MOVEA */
{ op_2048_0_comp_nf, 8264, 0x00000000 }, /* MOVEA */
{ op_2050_0_comp_nf, 8272, 0x00000000 }, /* MOVEA */
{ op_2058_0_comp_nf, 8280, 0x00000000 }, /* MOVEA */
{ op_2060_0_comp_nf, 8288, 0x00000000 }, /* MOVEA */
{ op_2068_0_comp_nf, 8296, 0x00000002 }, /* MOVEA */
{ op_2070_0_comp_nf, 8304, 0x00000002 }, /* MOVEA */
{ op_2078_0_comp_nf, 8312, 0x00000002 }, /* MOVEA */
{ op_2079_0_comp_nf, 8313, 0x00000002 }, /* MOVEA */
{ op_207a_0_comp_nf, 8314, 0x00000002 }, /* MOVEA */
{ op_207b_0_comp_nf, 8315, 0x00000002 }, /* MOVEA */
{ op_207c_0_comp_nf, 8316, 0x00000002 }, /* MOVEA */
{ op_2080_0_comp_nf, 8320, 0x00000000 }, /* MOVE */
{ op_2088_0_comp_nf, 8328, 0x00000000 }, /* MOVE */
{ op_2090_0_comp_nf, 8336, 0x00000000 }, /* MOVE */
{ op_2098_0_comp_nf, 8344, 0x00000000 }, /* MOVE */
{ op_20a0_0_comp_nf, 8352, 0x00000000 }, /* MOVE */
{ op_20a8_0_comp_nf, 8360, 0x00000002 }, /* MOVE */
{ op_20b0_0_comp_nf, 8368, 0x00000002 }, /* MOVE */
{ op_20b8_0_comp_nf, 8376, 0x00000002 }, /* MOVE */
{ op_20b9_0_comp_nf, 8377, 0x00000002 }, /* MOVE */
{ op_20ba_0_comp_nf, 8378, 0x00000002 }, /* MOVE */
{ op_20bb_0_comp_nf, 8379, 0x00000002 }, /* MOVE */
{ op_20bc_0_comp_nf, 8380, 0x00000002 }, /* MOVE */
{ op_20c0_0_comp_nf, 8384, 0x00000000 }, /* MOVE */
{ op_20c8_0_comp_nf, 8392, 0x00000000 }, /* MOVE */
{ op_20d0_0_comp_nf, 8400, 0x00000000 }, /* MOVE */
{ op_20d8_0_comp_nf, 8408, 0x00000000 }, /* MOVE */
{ op_20e0_0_comp_nf, 8416, 0x00000000 }, /* MOVE */
{ op_20e8_0_comp_nf, 8424, 0x00000002 }, /* MOVE */
{ op_20f0_0_comp_nf, 8432, 0x00000002 }, /* MOVE */
{ op_20f8_0_comp_nf, 8440, 0x00000002 }, /* MOVE */
{ op_20f9_0_comp_nf, 8441, 0x00000002 }, /* MOVE */
{ op_20fa_0_comp_nf, 8442, 0x00000002 }, /* MOVE */
{ op_20fb_0_comp_nf, 8443, 0x00000002 }, /* MOVE */
{ op_20fc_0_comp_nf, 8444, 0x00000002 }, /* MOVE */
{ op_2100_0_comp_nf, 8448, 0x00000000 }, /* MOVE */
{ op_2108_0_comp_nf, 8456, 0x00000000 }, /* MOVE */
{ op_2110_0_comp_nf, 8464, 0x00000000 }, /* MOVE */
{ op_2118_0_comp_nf, 8472, 0x00000000 }, /* MOVE */
{ op_2120_0_comp_nf, 8480, 0x00000000 }, /* MOVE */
{ op_2128_0_comp_nf, 8488, 0x00000002 }, /* MOVE */
{ op_2130_0_comp_nf, 8496, 0x00000002 }, /* MOVE */
{ op_2138_0_comp_nf, 8504, 0x00000002 }, /* MOVE */
{ op_2139_0_comp_nf, 8505, 0x00000002 }, /* MOVE */
{ op_213a_0_comp_nf, 8506, 0x00000002 }, /* MOVE */
{ op_213b_0_comp_nf, 8507, 0x00000002 }, /* MOVE */
{ op_213c_0_comp_nf, 8508, 0x00000002 }, /* MOVE */
{ op_2140_0_comp_nf, 8512, 0x00000002 }, /* MOVE */
{ op_2148_0_comp_nf, 8520, 0x00000002 }, /* MOVE */
{ op_2150_0_comp_nf, 8528, 0x00000002 }, /* MOVE */
{ op_2158_0_comp_nf, 8536, 0x00000002 }, /* MOVE */
{ op_2160_0_comp_nf, 8544, 0x00000002 }, /* MOVE */
{ op_2168_0_comp_nf, 8552, 0x00000002 }, /* MOVE */
{ op_2170_0_comp_nf, 8560, 0x00000002 }, /* MOVE */
{ op_2178_0_comp_nf, 8568, 0x00000002 }, /* MOVE */
{ op_2179_0_comp_nf, 8569, 0x00000002 }, /* MOVE */
{ op_217a_0_comp_nf, 8570, 0x00000002 }, /* MOVE */
{ op_217b_0_comp_nf, 8571, 0x00000002 }, /* MOVE */
{ op_217c_0_comp_nf, 8572, 0x00000002 }, /* MOVE */
{ op_2180_0_comp_nf, 8576, 0x00000002 }, /* MOVE */
{ op_2188_0_comp_nf, 8584, 0x00000002 }, /* MOVE */
{ op_2190_0_comp_nf, 8592, 0x00000002 }, /* MOVE */
{ op_2198_0_comp_nf, 8600, 0x00000002 }, /* MOVE */
{ op_21a0_0_comp_nf, 8608, 0x00000002 }, /* MOVE */
{ op_21a8_0_comp_nf, 8616, 0x00000002 }, /* MOVE */
{ op_21b0_0_comp_nf, 8624, 0x00000002 }, /* MOVE */
{ op_21b8_0_comp_nf, 8632, 0x00000002 }, /* MOVE */
{ op_21b9_0_comp_nf, 8633, 0x00000002 }, /* MOVE */
{ op_21ba_0_comp_nf, 8634, 0x00000002 }, /* MOVE */
{ op_21bb_0_comp_nf, 8635, 0x00000002 }, /* MOVE */
{ op_21bc_0_comp_nf, 8636, 0x00000002 }, /* MOVE */
{ op_21c0_0_comp_nf, 8640, 0x00000002 }, /* MOVE */
{ op_21c8_0_comp_nf, 8648, 0x00000002 }, /* MOVE */
{ op_21d0_0_comp_nf, 8656, 0x00000002 }, /* MOVE */
{ op_21d8_0_comp_nf, 8664, 0x00000002 }, /* MOVE */
{ op_21e0_0_comp_nf, 8672, 0x00000002 }, /* MOVE */
{ op_21e8_0_comp_nf, 8680, 0x00000002 }, /* MOVE */
{ op_21f0_0_comp_nf, 8688, 0x00000002 }, /* MOVE */
{ op_21f8_0_comp_nf, 8696, 0x00000002 }, /* MOVE */
{ op_21f9_0_comp_nf, 8697, 0x00000002 }, /* MOVE */
{ op_21fa_0_comp_nf, 8698, 0x00000002 }, /* MOVE */
{ op_21fb_0_comp_nf, 8699, 0x00000002 }, /* MOVE */
{ op_21fc_0_comp_nf, 8700, 0x00000002 }, /* MOVE */
{ op_23c0_0_comp_nf, 9152, 0x00000002 }, /* MOVE */
{ op_23c8_0_comp_nf, 9160, 0x00000002 }, /* MOVE */
{ op_23d0_0_comp_nf, 9168, 0x00000002 }, /* MOVE */
{ op_23d8_0_comp_nf, 9176, 0x00000002 }, /* MOVE */
{ op_23e0_0_comp_nf, 9184, 0x00000002 }, /* MOVE */
{ op_23e8_0_comp_nf, 9192, 0x00000002 }, /* MOVE */
{ op_23f0_0_comp_nf, 9200, 0x00000002 }, /* MOVE */
{ op_23f8_0_comp_nf, 9208, 0x00000002 }, /* MOVE */
{ op_23f9_0_comp_nf, 9209, 0x00000002 }, /* MOVE */
{ op_23fa_0_comp_nf, 9210, 0x00000002 }, /* MOVE */
{ op_23fb_0_comp_nf, 9211, 0x00000002 }, /* MOVE */
{ op_23fc_0_comp_nf, 9212, 0x00000002 }, /* MOVE */
{ op_3000_0_comp_nf, 12288, 0x00000000 }, /* MOVE */
{ op_3008_0_comp_nf, 12296, 0x00000000 }, /* MOVE */
{ op_3010_0_comp_nf, 12304, 0x00000000 }, /* MOVE */
{ op_3018_0_comp_nf, 12312, 0x00000000 }, /* MOVE */
{ op_3020_0_comp_nf, 12320, 0x00000000 }, /* MOVE */
{ op_3028_0_comp_nf, 12328, 0x00000002 }, /* MOVE */
{ op_3030_0_comp_nf, 12336, 0x00000002 }, /* MOVE */
{ op_3038_0_comp_nf, 12344, 0x00000002 }, /* MOVE */
{ op_3039_0_comp_nf, 12345, 0x00000002 }, /* MOVE */
{ op_303a_0_comp_nf, 12346, 0x00000002 }, /* MOVE */
{ op_303b_0_comp_nf, 12347, 0x00000002 }, /* MOVE */
{ op_303c_0_comp_nf, 12348, 0x00000002 }, /* MOVE */
{ op_3040_0_comp_nf, 12352, 0x00000000 }, /* MOVEA */
{ op_3048_0_comp_nf, 12360, 0x00000000 }, /* MOVEA */
{ op_3050_0_comp_nf, 12368, 0x00000000 }, /* MOVEA */
{ op_3058_0_comp_nf, 12376, 0x00000000 }, /* MOVEA */
{ op_3060_0_comp_nf, 12384, 0x00000000 }, /* MOVEA */
{ op_3068_0_comp_nf, 12392, 0x00000002 }, /* MOVEA */
{ op_3070_0_comp_nf, 12400, 0x00000002 }, /* MOVEA */
{ op_3078_0_comp_nf, 12408, 0x00000002 }, /* MOVEA */
{ op_3079_0_comp_nf, 12409, 0x00000002 }, /* MOVEA */
{ op_307a_0_comp_nf, 12410, 0x00000002 }, /* MOVEA */
{ op_307b_0_comp_nf, 12411, 0x00000002 }, /* MOVEA */
{ op_307c_0_comp_nf, 12412, 0x00000002 }, /* MOVEA */
{ op_3080_0_comp_nf, 12416, 0x00000000 }, /* MOVE */
{ op_3088_0_comp_nf, 12424, 0x00000000 }, /* MOVE */
{ op_3090_0_comp_nf, 12432, 0x00000000 }, /* MOVE */
{ op_3098_0_comp_nf, 12440, 0x00000000 }, /* MOVE */
{ op_30a0_0_comp_nf, 12448, 0x00000000 }, /* MOVE */
{ op_30a8_0_comp_nf, 12456, 0x00000002 }, /* MOVE */
{ op_30b0_0_comp_nf, 12464, 0x00000002 }, /* MOVE */
{ op_30b8_0_comp_nf, 12472, 0x00000002 }, /* MOVE */
{ op_30b9_0_comp_nf, 12473, 0x00000002 }, /* MOVE */
{ op_30ba_0_comp_nf, 12474, 0x00000002 }, /* MOVE */
{ op_30bb_0_comp_nf, 12475, 0x00000002 }, /* MOVE */
{ op_30bc_0_comp_nf, 12476, 0x00000002 }, /* MOVE */
{ op_30c0_0_comp_nf, 12480, 0x00000000 }, /* MOVE */
{ op_30c8_0_comp_nf, 12488, 0x00000000 }, /* MOVE */
{ op_30d0_0_comp_nf, 12496, 0x00000000 }, /* MOVE */
{ op_30d8_0_comp_nf, 12504, 0x00000000 }, /* MOVE */
{ op_30e0_0_comp_nf, 12512, 0x00000000 }, /* MOVE */
{ op_30e8_0_comp_nf, 12520, 0x00000002 }, /* MOVE */
{ op_30f0_0_comp_nf, 12528, 0x00000002 }, /* MOVE */
{ op_30f8_0_comp_nf, 12536, 0x00000002 }, /* MOVE */
{ op_30f9_0_comp_nf, 12537, 0x00000002 }, /* MOVE */
{ op_30fa_0_comp_nf, 12538, 0x00000002 }, /* MOVE */
{ op_30fb_0_comp_nf, 12539, 0x00000002 }, /* MOVE */
{ op_30fc_0_comp_nf, 12540, 0x00000002 }, /* MOVE */
{ op_3100_0_comp_nf, 12544, 0x00000000 }, /* MOVE */
{ op_3108_0_comp_nf, 12552, 0x00000000 }, /* MOVE */
{ op_3110_0_comp_nf, 12560, 0x00000000 }, /* MOVE */
{ op_3118_0_comp_nf, 12568, 0x00000000 }, /* MOVE */
{ op_3120_0_comp_nf, 12576, 0x00000000 }, /* MOVE */
{ op_3128_0_comp_nf, 12584, 0x00000002 }, /* MOVE */
{ op_3130_0_comp_nf, 12592, 0x00000002 }, /* MOVE */
{ op_3138_0_comp_nf, 12600, 0x00000002 }, /* MOVE */
{ op_3139_0_comp_nf, 12601, 0x00000002 }, /* MOVE */
{ op_313a_0_comp_nf, 12602, 0x00000002 }, /* MOVE */
{ op_313b_0_comp_nf, 12603, 0x00000002 }, /* MOVE */
{ op_313c_0_comp_nf, 12604, 0x00000002 }, /* MOVE */
{ op_3140_0_comp_nf, 12608, 0x00000002 }, /* MOVE */
{ op_3148_0_comp_nf, 12616, 0x00000002 }, /* MOVE */
{ op_3150_0_comp_nf, 12624, 0x00000002 }, /* MOVE */
{ op_3158_0_comp_nf, 12632, 0x00000002 }, /* MOVE */
{ op_3160_0_comp_nf, 12640, 0x00000002 }, /* MOVE */
{ op_3168_0_comp_nf, 12648, 0x00000002 }, /* MOVE */
{ op_3170_0_comp_nf, 12656, 0x00000002 }, /* MOVE */
{ op_3178_0_comp_nf, 12664, 0x00000002 }, /* MOVE */
{ op_3179_0_comp_nf, 12665, 0x00000002 }, /* MOVE */
{ op_317a_0_comp_nf, 12666, 0x00000002 }, /* MOVE */
{ op_317b_0_comp_nf, 12667, 0x00000002 }, /* MOVE */
{ op_317c_0_comp_nf, 12668, 0x00000002 }, /* MOVE */
{ op_3180_0_comp_nf, 12672, 0x00000002 }, /* MOVE */
{ op_3188_0_comp_nf, 12680, 0x00000002 }, /* MOVE */
{ op_3190_0_comp_nf, 12688, 0x00000002 }, /* MOVE */
{ op_3198_0_comp_nf, 12696, 0x00000002 }, /* MOVE */
{ op_31a0_0_comp_nf, 12704, 0x00000002 }, /* MOVE */
{ op_31a8_0_comp_nf, 12712, 0x00000002 }, /* MOVE */
{ op_31b0_0_comp_nf, 12720, 0x00000002 }, /* MOVE */
{ op_31b8_0_comp_nf, 12728, 0x00000002 }, /* MOVE */
{ op_31b9_0_comp_nf, 12729, 0x00000002 }, /* MOVE */
{ op_31ba_0_comp_nf, 12730, 0x00000002 }, /* MOVE */
{ op_31bb_0_comp_nf, 12731, 0x00000002 }, /* MOVE */
{ op_31bc_0_comp_nf, 12732, 0x00000002 }, /* MOVE */
{ op_31c0_0_comp_nf, 12736, 0x00000002 }, /* MOVE */
{ op_31c8_0_comp_nf, 12744, 0x00000002 }, /* MOVE */
{ op_31d0_0_comp_nf, 12752, 0x00000002 }, /* MOVE */
{ op_31d8_0_comp_nf, 12760, 0x00000002 }, /* MOVE */
{ op_31e0_0_comp_nf, 12768, 0x00000002 }, /* MOVE */
{ op_31e8_0_comp_nf, 12776, 0x00000002 }, /* MOVE */
{ op_31f0_0_comp_nf, 12784, 0x00000002 }, /* MOVE */
{ op_31f8_0_comp_nf, 12792, 0x00000002 }, /* MOVE */
{ op_31f9_0_comp_nf, 12793, 0x00000002 }, /* MOVE */
{ op_31fa_0_comp_nf, 12794, 0x00000002 }, /* MOVE */
{ op_31fb_0_comp_nf, 12795, 0x00000002 }, /* MOVE */
{ op_31fc_0_comp_nf, 12796, 0x00000002 }, /* MOVE */
{ op_33c0_0_comp_nf, 13248, 0x00000002 }, /* MOVE */
{ op_33c8_0_comp_nf, 13256, 0x00000002 }, /* MOVE */
{ op_33d0_0_comp_nf, 13264, 0x00000002 }, /* MOVE */
{ op_33d8_0_comp_nf, 13272, 0x00000002 }, /* MOVE */
{ op_33e0_0_comp_nf, 13280, 0x00000002 }, /* MOVE */
{ op_33e8_0_comp_nf, 13288, 0x00000002 }, /* MOVE */
{ op_33f0_0_comp_nf, 13296, 0x00000002 }, /* MOVE */
{ op_33f8_0_comp_nf, 13304, 0x00000002 }, /* MOVE */
{ op_33f9_0_comp_nf, 13305, 0x00000002 }, /* MOVE */
{ op_33fa_0_comp_nf, 13306, 0x00000002 }, /* MOVE */
{ op_33fb_0_comp_nf, 13307, 0x00000002 }, /* MOVE */
{ op_33fc_0_comp_nf, 13308, 0x00000002 }, /* MOVE */
{ op_4000_0_comp_nf, 16384, 0x00000008 }, /* NEGX */
{ op_4010_0_comp_nf, 16400, 0x00000008 }, /* NEGX */
{ op_4018_0_comp_nf, 16408, 0x00000008 }, /* NEGX */
{ op_4020_0_comp_nf, 16416, 0x00000008 }, /* NEGX */
{ op_4028_0_comp_nf, 16424, 0x0000000a }, /* NEGX */
{ op_4030_0_comp_nf, 16432, 0x0000000a }, /* NEGX */
{ op_4038_0_comp_nf, 16440, 0x0000000a }, /* NEGX */
{ op_4039_0_comp_nf, 16441, 0x0000000a }, /* NEGX */
{ op_4040_0_comp_nf, 16448, 0x00000008 }, /* NEGX */
{ op_4050_0_comp_nf, 16464, 0x00000008 }, /* NEGX */
{ op_4058_0_comp_nf, 16472, 0x00000008 }, /* NEGX */
{ op_4060_0_comp_nf, 16480, 0x00000008 }, /* NEGX */
{ op_4068_0_comp_nf, 16488, 0x0000000a }, /* NEGX */
{ op_4070_0_comp_nf, 16496, 0x0000000a }, /* NEGX */
{ op_4078_0_comp_nf, 16504, 0x0000000a }, /* NEGX */
{ op_4079_0_comp_nf, 16505, 0x0000000a }, /* NEGX */
{ op_4080_0_comp_nf, 16512, 0x00000008 }, /* NEGX */
{ op_4090_0_comp_nf, 16528, 0x00000008 }, /* NEGX */
{ op_4098_0_comp_nf, 16536, 0x00000008 }, /* NEGX */
{ op_40a0_0_comp_nf, 16544, 0x00000008 }, /* NEGX */
{ op_40a8_0_comp_nf, 16552, 0x0000000a }, /* NEGX */
{ op_40b0_0_comp_nf, 16560, 0x0000000a }, /* NEGX */
{ op_40b8_0_comp_nf, 16568, 0x0000000a }, /* NEGX */
{ op_40b9_0_comp_nf, 16569, 0x0000000a }, /* NEGX */
{ NULL, 16576, 0x00000001 }, /* MVSR2 */
{ NULL, 16592, 0x00000001 }, /* MVSR2 */
{ NULL, 16600, 0x00000001 }, /* MVSR2 */
{ NULL, 16608, 0x00000001 }, /* MVSR2 */
{ NULL, 16616, 0x00000001 }, /* MVSR2 */
{ NULL, 16624, 0x00000001 }, /* MVSR2 */
{ NULL, 16632, 0x00000001 }, /* MVSR2 */
{ NULL, 16633, 0x00000001 }, /* MVSR2 */
{ NULL, 16640, 0x00000001 }, /* CHK */
{ NULL, 16656, 0x00000001 }, /* CHK */
{ NULL, 16664, 0x00000001 }, /* CHK */
{ NULL, 16672, 0x00000001 }, /* CHK */
{ NULL, 16680, 0x00000001 }, /* CHK */
{ NULL, 16688, 0x00000001 }, /* CHK */
{ NULL, 16696, 0x00000001 }, /* CHK */
{ NULL, 16697, 0x00000001 }, /* CHK */
{ NULL, 16698, 0x00000001 }, /* CHK */
{ NULL, 16699, 0x00000001 }, /* CHK */
{ NULL, 16700, 0x00000001 }, /* CHK */
{ NULL, 16768, 0x00000001 }, /* CHK */
{ NULL, 16784, 0x00000001 }, /* CHK */
{ NULL, 16792, 0x00000001 }, /* CHK */
{ NULL, 16800, 0x00000001 }, /* CHK */
{ NULL, 16808, 0x00000001 }, /* CHK */
{ NULL, 16816, 0x00000001 }, /* CHK */
{ NULL, 16824, 0x00000001 }, /* CHK */
{ NULL, 16825, 0x00000001 }, /* CHK */
{ NULL, 16826, 0x00000001 }, /* CHK */
{ NULL, 16827, 0x00000001 }, /* CHK */
{ NULL, 16828, 0x00000001 }, /* CHK */
{ op_41d0_0_comp_nf, 16848, 0x00000000 }, /* LEA */
{ op_41e8_0_comp_nf, 16872, 0x00000002 }, /* LEA */
{ op_41f0_0_comp_nf, 16880, 0x00000002 }, /* LEA */
{ op_41f8_0_comp_nf, 16888, 0x00000002 }, /* LEA */
{ op_41f9_0_comp_nf, 16889, 0x00000002 }, /* LEA */
{ op_41fa_0_comp_nf, 16890, 0x00000002 }, /* LEA */
{ op_41fb_0_comp_nf, 16891, 0x00000002 }, /* LEA */
{ op_4200_0_comp_nf, 16896, 0x00000000 }, /* CLR */
{ op_4210_0_comp_nf, 16912, 0x00000000 }, /* CLR */
{ op_4218_0_comp_nf, 16920, 0x00000000 }, /* CLR */
{ op_4220_0_comp_nf, 16928, 0x00000000 }, /* CLR */
{ op_4228_0_comp_nf, 16936, 0x00000002 }, /* CLR */
{ op_4230_0_comp_nf, 16944, 0x00000002 }, /* CLR */
{ op_4238_0_comp_nf, 16952, 0x00000002 }, /* CLR */
{ op_4239_0_comp_nf, 16953, 0x00000002 }, /* CLR */
{ op_4240_0_comp_nf, 16960, 0x00000000 }, /* CLR */
{ op_4250_0_comp_nf, 16976, 0x00000000 }, /* CLR */
{ op_4258_0_comp_nf, 16984, 0x00000000 }, /* CLR */
{ op_4260_0_comp_nf, 16992, 0x00000000 }, /* CLR */
{ op_4268_0_comp_nf, 17000, 0x00000002 }, /* CLR */
{ op_4270_0_comp_nf, 17008, 0x00000002 }, /* CLR */
{ op_4278_0_comp_nf, 17016, 0x00000002 }, /* CLR */
{ op_4279_0_comp_nf, 17017, 0x00000002 }, /* CLR */
{ op_4280_0_comp_nf, 17024, 0x00000000 }, /* CLR */
{ op_4290_0_comp_nf, 17040, 0x00000000 }, /* CLR */
{ op_4298_0_comp_nf, 17048, 0x00000000 }, /* CLR */
{ op_42a0_0_comp_nf, 17056, 0x00000000 }, /* CLR */
{ op_42a8_0_comp_nf, 17064, 0x00000002 }, /* CLR */
{ op_42b0_0_comp_nf, 17072, 0x00000002 }, /* CLR */
{ op_42b8_0_comp_nf, 17080, 0x00000002 }, /* CLR */
{ op_42b9_0_comp_nf, 17081, 0x00000002 }, /* CLR */
{ NULL, 17088, 0x00000001 }, /* MVSR2 */
{ NULL, 17104, 0x00000001 }, /* MVSR2 */
{ NULL, 17112, 0x00000001 }, /* MVSR2 */
{ NULL, 17120, 0x00000001 }, /* MVSR2 */
{ NULL, 17128, 0x00000001 }, /* MVSR2 */
{ NULL, 17136, 0x00000001 }, /* MVSR2 */
{ NULL, 17144, 0x00000001 }, /* MVSR2 */
{ NULL, 17145, 0x00000001 }, /* MVSR2 */
{ op_4400_0_comp_nf, 17408, 0x00000000 }, /* NEG */
{ op_4410_0_comp_nf, 17424, 0x00000000 }, /* NEG */
{ op_4418_0_comp_nf, 17432, 0x00000000 }, /* NEG */
{ op_4420_0_comp_nf, 17440, 0x00000000 }, /* NEG */
{ op_4428_0_comp_nf, 17448, 0x00000002 }, /* NEG */
{ op_4430_0_comp_nf, 17456, 0x00000002 }, /* NEG */
{ op_4438_0_comp_nf, 17464, 0x00000002 }, /* NEG */
{ op_4439_0_comp_nf, 17465, 0x00000002 }, /* NEG */
{ op_4440_0_comp_nf, 17472, 0x00000000 }, /* NEG */
{ op_4450_0_comp_nf, 17488, 0x00000000 }, /* NEG */
{ op_4458_0_comp_nf, 17496, 0x00000000 }, /* NEG */
{ op_4460_0_comp_nf, 17504, 0x00000000 }, /* NEG */
{ op_4468_0_comp_nf, 17512, 0x00000002 }, /* NEG */
{ op_4470_0_comp_nf, 17520, 0x00000002 }, /* NEG */
{ op_4478_0_comp_nf, 17528, 0x00000002 }, /* NEG */
{ op_4479_0_comp_nf, 17529, 0x00000002 }, /* NEG */
{ op_4480_0_comp_nf, 17536, 0x00000000 }, /* NEG */
{ op_4490_0_comp_nf, 17552, 0x00000000 }, /* NEG */
{ op_4498_0_comp_nf, 17560, 0x00000000 }, /* NEG */
{ op_44a0_0_comp_nf, 17568, 0x00000000 }, /* NEG */
{ op_44a8_0_comp_nf, 17576, 0x00000002 }, /* NEG */
{ op_44b0_0_comp_nf, 17584, 0x00000002 }, /* NEG */
{ op_44b8_0_comp_nf, 17592, 0x00000002 }, /* NEG */
{ op_44b9_0_comp_nf, 17593, 0x00000002 }, /* NEG */
{ NULL, 17600, 0x00000001 }, /* MV2SR */
{ NULL, 17616, 0x00000001 }, /* MV2SR */
{ NULL, 17624, 0x00000001 }, /* MV2SR */
{ NULL, 17632, 0x00000001 }, /* MV2SR */
{ NULL, 17640, 0x00000001 }, /* MV2SR */
{ NULL, 17648, 0x00000001 }, /* MV2SR */
{ NULL, 17656, 0x00000001 }, /* MV2SR */
{ NULL, 17657, 0x00000001 }, /* MV2SR */
{ NULL, 17658, 0x00000001 }, /* MV2SR */
{ NULL, 17659, 0x00000001 }, /* MV2SR */
{ NULL, 17660, 0x00000001 }, /* MV2SR */
{ op_4600_0_comp_nf, 17920, 0x00000000 }, /* NOT */
{ op_4610_0_comp_nf, 17936, 0x00000000 }, /* NOT */
{ op_4618_0_comp_nf, 17944, 0x00000000 }, /* NOT */
{ op_4620_0_comp_nf, 17952, 0x00000000 }, /* NOT */
{ op_4628_0_comp_nf, 17960, 0x00000002 }, /* NOT */
{ op_4630_0_comp_nf, 17968, 0x00000002 }, /* NOT */
{ op_4638_0_comp_nf, 17976, 0x00000002 }, /* NOT */
{ op_4639_0_comp_nf, 17977, 0x00000002 }, /* NOT */
{ op_4640_0_comp_nf, 17984, 0x00000000 }, /* NOT */
{ op_4650_0_comp_nf, 18000, 0x00000000 }, /* NOT */
{ op_4658_0_comp_nf, 18008, 0x00000000 }, /* NOT */
{ op_4660_0_comp_nf, 18016, 0x00000000 }, /* NOT */
{ op_4668_0_comp_nf, 18024, 0x00000002 }, /* NOT */
{ op_4670_0_comp_nf, 18032, 0x00000002 }, /* NOT */
{ op_4678_0_comp_nf, 18040, 0x00000002 }, /* NOT */
{ op_4679_0_comp_nf, 18041, 0x00000002 }, /* NOT */
{ op_4680_0_comp_nf, 18048, 0x00000000 }, /* NOT */
{ op_4690_0_comp_nf, 18064, 0x00000000 }, /* NOT */
{ op_4698_0_comp_nf, 18072, 0x00000000 }, /* NOT */
{ op_46a0_0_comp_nf, 18080, 0x00000000 }, /* NOT */
{ op_46a8_0_comp_nf, 18088, 0x00000002 }, /* NOT */
{ op_46b0_0_comp_nf, 18096, 0x00000002 }, /* NOT */
{ op_46b8_0_comp_nf, 18104, 0x00000002 }, /* NOT */
{ op_46b9_0_comp_nf, 18105, 0x00000002 }, /* NOT */
{ NULL, 18112, 0x00000001 }, /* MV2SR */
{ NULL, 18128, 0x00000001 }, /* MV2SR */
{ NULL, 18136, 0x00000001 }, /* MV2SR */
{ NULL, 18144, 0x00000001 }, /* MV2SR */
{ NULL, 18152, 0x00000001 }, /* MV2SR */
{ NULL, 18160, 0x00000001 }, /* MV2SR */
{ NULL, 18168, 0x00000001 }, /* MV2SR */
{ NULL, 18169, 0x00000001 }, /* MV2SR */
{ NULL, 18170, 0x00000001 }, /* MV2SR */
{ NULL, 18171, 0x00000001 }, /* MV2SR */
{ NULL, 18172, 0x00000001 }, /* MV2SR */
#ifdef CPU_AARCH64
{ op_4800_0_comp_nf, 18432, 0x00000008 }, /* NBCD */
#else
{ NULL, 18432, 0x00000000 }, /* NBCD */
#endif
{ op_4808_0_comp_nf, 18440, 0x00000002 }, /* LINK */
#ifdef CPU_AARCH64
{ op_4810_0_comp_nf, 18448, 0x00000008 }, /* NBCD */
#else
{ NULL, 18448, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4818_0_comp_nf, 18456, 0x00000008 }, /* NBCD */
#else
{ NULL, 18456, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4820_0_comp_nf, 18464, 0x00000008 }, /* NBCD */
#else
{ NULL, 18464, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4828_0_comp_nf, 18472, 0x00000008 }, /* NBCD */
#else
{ NULL, 18472, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4830_0_comp_nf, 18480, 0x00000008 }, /* NBCD */
#else
{ NULL, 18480, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4838_0_comp_nf, 18488, 0x00000008 }, /* NBCD */
#else
{ NULL, 18488, 0x00000000 }, /* NBCD */
#endif
#ifdef CPU_AARCH64
{ op_4839_0_comp_nf, 18489, 0x00000008 }, /* NBCD */
#else
{ NULL, 18489, 0x00000000 }, /* NBCD */
#endif
{ op_4840_0_comp_nf, 18496, 0x00000000 }, /* SWAP */
{ NULL, 18504, 0x00000001 }, /* BKPT */
{ op_4850_0_comp_nf, 18512, 0x00000000 }, /* PEA */
{ op_4868_0_comp_nf, 18536, 0x00000002 }, /* PEA */
{ op_4870_0_comp_nf, 18544, 0x00000002 }, /* PEA */
{ op_4878_0_comp_nf, 18552, 0x00000002 }, /* PEA */
{ op_4879_0_comp_nf, 18553, 0x00000002 }, /* PEA */
{ op_487a_0_comp_nf, 18554, 0x00000002 }, /* PEA */
{ op_487b_0_comp_nf, 18555, 0x00000002 }, /* PEA */
{ op_4880_0_comp_nf, 18560, 0x00000000 }, /* EXT */
{ op_4890_0_comp_nf, 18576, 0x00000002 }, /* MVMLE */
{ op_48a0_0_comp_nf, 18592, 0x00000002 }, /* MVMLE */
{ op_48a8_0_comp_nf, 18600, 0x00000002 }, /* MVMLE */
{ op_48b0_0_comp_nf, 18608, 0x00000002 }, /* MVMLE */
{ op_48b8_0_comp_nf, 18616, 0x00000002 }, /* MVMLE */
{ op_48b9_0_comp_nf, 18617, 0x00000002 }, /* MVMLE */
{ op_48c0_0_comp_nf, 18624, 0x00000000 }, /* EXT */
{ op_48d0_0_comp_nf, 18640, 0x00000002 }, /* MVMLE */
{ op_48e0_0_comp_nf, 18656, 0x00000002 }, /* MVMLE */
{ op_48e8_0_comp_nf, 18664, 0x00000002 }, /* MVMLE */
{ op_48f0_0_comp_nf, 18672, 0x00000002 }, /* MVMLE */
{ op_48f8_0_comp_nf, 18680, 0x00000002 }, /* MVMLE */
{ op_48f9_0_comp_nf, 18681, 0x00000002 }, /* MVMLE */
{ op_49c0_0_comp_nf, 18880, 0x00000000 }, /* EXT */
{ op_4a00_0_comp_nf, 18944, 0x00000000 }, /* TST */
{ op_4a10_0_comp_nf, 18960, 0x00000000 }, /* TST */
{ op_4a18_0_comp_nf, 18968, 0x00000000 }, /* TST */
{ op_4a20_0_comp_nf, 18976, 0x00000000 }, /* TST */
{ op_4a28_0_comp_nf, 18984, 0x00000002 }, /* TST */
{ op_4a30_0_comp_nf, 18992, 0x00000002 }, /* TST */
{ op_4a38_0_comp_nf, 19000, 0x00000002 }, /* TST */
{ op_4a39_0_comp_nf, 19001, 0x00000002 }, /* TST */
{ op_4a3a_0_comp_nf, 19002, 0x00000002 }, /* TST */
{ op_4a3b_0_comp_nf, 19003, 0x00000002 }, /* TST */
{ op_4a3c_0_comp_nf, 19004, 0x00000002 }, /* TST */
{ op_4a40_0_comp_nf, 19008, 0x00000000 }, /* TST */
{ op_4a48_0_comp_nf, 19016, 0x00000000 }, /* TST */
{ op_4a50_0_comp_nf, 19024, 0x00000000 }, /* TST */
{ op_4a58_0_comp_nf, 19032, 0x00000000 }, /* TST */
{ op_4a60_0_comp_nf, 19040, 0x00000000 }, /* TST */
{ op_4a68_0_comp_nf, 19048, 0x00000002 }, /* TST */
{ op_4a70_0_comp_nf, 19056, 0x00000002 }, /* TST */
{ op_4a78_0_comp_nf, 19064, 0x00000002 }, /* TST */
{ op_4a79_0_comp_nf, 19065, 0x00000002 }, /* TST */
{ op_4a7a_0_comp_nf, 19066, 0x00000002 }, /* TST */
{ op_4a7b_0_comp_nf, 19067, 0x00000002 }, /* TST */
{ op_4a7c_0_comp_nf, 19068, 0x00000002 }, /* TST */
{ op_4a80_0_comp_nf, 19072, 0x00000000 }, /* TST */
{ op_4a88_0_comp_nf, 19080, 0x00000000 }, /* TST */
{ op_4a90_0_comp_nf, 19088, 0x00000000 }, /* TST */
{ op_4a98_0_comp_nf, 19096, 0x00000000 }, /* TST */
{ op_4aa0_0_comp_nf, 19104, 0x00000000 }, /* TST */
{ op_4aa8_0_comp_nf, 19112, 0x00000002 }, /* TST */
{ op_4ab0_0_comp_nf, 19120, 0x00000002 }, /* TST */
{ op_4ab8_0_comp_nf, 19128, 0x00000002 }, /* TST */
{ op_4ab9_0_comp_nf, 19129, 0x00000002 }, /* TST */
{ op_4aba_0_comp_nf, 19130, 0x00000002 }, /* TST */
{ op_4abb_0_comp_nf, 19131, 0x00000002 }, /* TST */
{ op_4abc_0_comp_nf, 19132, 0x00000002 }, /* TST */
{ NULL, 19136, 0x00000000 }, /* TAS */
{ NULL, 19152, 0x00000000 }, /* TAS */
{ NULL, 19160, 0x00000000 }, /* TAS */
{ NULL, 19168, 0x00000000 }, /* TAS */
{ NULL, 19176, 0x00000000 }, /* TAS */
{ NULL, 19184, 0x00000000 }, /* TAS */
{ NULL, 19192, 0x00000000 }, /* TAS */
{ NULL, 19193, 0x00000000 }, /* TAS */
{ op_4c00_0_comp_nf, 19456, 0x00000002 }, /* MULL */
{ op_4c10_0_comp_nf, 19472, 0x00000002 }, /* MULL */
{ op_4c18_0_comp_nf, 19480, 0x00000002 }, /* MULL */
{ op_4c20_0_comp_nf, 19488, 0x00000002 }, /* MULL */
{ op_4c28_0_comp_nf, 19496, 0x00000002 }, /* MULL */
{ op_4c30_0_comp_nf, 19504, 0x00000002 }, /* MULL */
{ op_4c38_0_comp_nf, 19512, 0x00000002 }, /* MULL */
{ op_4c39_0_comp_nf, 19513, 0x00000002 }, /* MULL */
{ op_4c3a_0_comp_nf, 19514, 0x00000002 }, /* MULL */
{ op_4c3b_0_comp_nf, 19515, 0x00000002 }, /* MULL */
{ op_4c3c_0_comp_nf, 19516, 0x00000002 }, /* MULL */
{ op_4c40_0_comp_nf, 19520, 0x00000002 }, /* DIVL */
{ op_4c50_0_comp_nf, 19536, 0x00000002 }, /* DIVL */
{ op_4c58_0_comp_nf, 19544, 0x00000002 }, /* DIVL */
{ op_4c60_0_comp_nf, 19552, 0x00000002 }, /* DIVL */
{ op_4c68_0_comp_nf, 19560, 0x00000002 }, /* DIVL */
{ op_4c70_0_comp_nf, 19568, 0x00000002 }, /* DIVL */
{ op_4c78_0_comp_nf, 19576, 0x00000002 }, /* DIVL */
{ op_4c79_0_comp_nf, 19577, 0x00000002 }, /* DIVL */
{ op_4c7a_0_comp_nf, 19578, 0x00000002 }, /* DIVL */
{ op_4c7b_0_comp_nf, 19579, 0x00000002 }, /* DIVL */
{ op_4c7c_0_comp_nf, 19580, 0x00000002 }, /* DIVL */
{ op_4c90_0_comp_nf, 19600, 0x00000002 }, /* MVMEL */
{ op_4c98_0_comp_nf, 19608, 0x00000002 }, /* MVMEL */
{ op_4ca8_0_comp_nf, 19624, 0x00000002 }, /* MVMEL */
{ op_4cb0_0_comp_nf, 19632, 0x00000002 }, /* MVMEL */
{ op_4cb8_0_comp_nf, 19640, 0x00000002 }, /* MVMEL */
{ op_4cb9_0_comp_nf, 19641, 0x00000002 }, /* MVMEL */
{ op_4cba_0_comp_nf, 19642, 0x00000002 }, /* MVMEL */
{ op_4cbb_0_comp_nf, 19643, 0x00000002 }, /* MVMEL */
{ op_4cd0_0_comp_nf, 19664, 0x00000002 }, /* MVMEL */
{ op_4cd8_0_comp_nf, 19672, 0x00000002 }, /* MVMEL */
{ op_4ce8_0_comp_nf, 19688, 0x00000002 }, /* MVMEL */
{ op_4cf0_0_comp_nf, 19696, 0x00000002 }, /* MVMEL */
{ op_4cf8_0_comp_nf, 19704, 0x00000002 }, /* MVMEL */
{ op_4cf9_0_comp_nf, 19705, 0x00000002 }, /* MVMEL */
{ op_4cfa_0_comp_nf, 19706, 0x00000002 }, /* MVMEL */
{ op_4cfb_0_comp_nf, 19707, 0x00000002 }, /* MVMEL */
{ NULL, 20032, 0x00000001 }, /* TRAP */
{ op_4e50_0_comp_nf, 20048, 0x00000002 }, /* LINK */
{ op_4e58_0_comp_nf, 20056, 0x00000000 }, /* UNLK */
{ NULL, 20064, 0x00000001 }, /* MVR2USP */
{ NULL, 20072, 0x00000001 }, /* MVUSP2R */
{ NULL, 20080, 0x00000001 }, /* RESET */
{ op_4e71_0_comp_nf, 20081, 0x00000000 }, /* NOP */
{ NULL, 20082, 0x00000001 }, /* STOP */
{ NULL, 20083, 0x00000001 }, /* RTE */
{ op_4e74_0_comp_nf, 20084, 0x00000003 }, /* RTD */
{ op_4e75_0_comp_nf, 20085, 0x00000001 }, /* RTS */
{ NULL, 20086, 0x00000001 }, /* TRAPV */
{ NULL, 20087, 0x00000001 }, /* RTR */
{ NULL, 20090, 0x00000001 }, /* MOVEC2 */
{ NULL, 20091, 0x00000001 }, /* MOVE2C */
{ op_4e90_0_comp_nf, 20112, 0x00000001 }, /* JSR */
{ op_4ea8_0_comp_nf, 20136, 0x00000003 }, /* JSR */
{ op_4eb0_0_comp_nf, 20144, 0x00000003 }, /* JSR */
{ op_4eb8_0_comp_nf, 20152, 0x00000003 }, /* JSR */
{ op_4eb9_0_comp_nf, 20153, 0x00000003 }, /* JSR */
{ op_4eba_0_comp_nf, 20154, 0x00000003 }, /* JSR */
{ op_4ebb_0_comp_nf, 20155, 0x00000003 }, /* JSR */
{ op_4ed0_0_comp_nf, 20176, 0x00000001 }, /* JMP */
{ op_4ee8_0_comp_nf, 20200, 0x00000003 }, /* JMP */
{ op_4ef0_0_comp_nf, 20208, 0x00000003 }, /* JMP */
{ op_4ef8_0_comp_nf, 20216, 0x00000003 }, /* JMP */
{ op_4ef9_0_comp_nf, 20217, 0x00000003 }, /* JMP */
{ op_4efa_0_comp_nf, 20218, 0x00000003 }, /* JMP */
{ op_4efb_0_comp_nf, 20219, 0x00000003 }, /* JMP */
{ op_5000_0_comp_nf, 20480, 0x00000000 }, /* ADD */
{ op_5010_0_comp_nf, 20496, 0x00000000 }, /* ADD */
{ op_5018_0_comp_nf, 20504, 0x00000000 }, /* ADD */
{ op_5020_0_comp_nf, 20512, 0x00000000 }, /* ADD */
{ op_5028_0_comp_nf, 20520, 0x00000002 }, /* ADD */
{ op_5030_0_comp_nf, 20528, 0x00000002 }, /* ADD */
{ op_5038_0_comp_nf, 20536, 0x00000002 }, /* ADD */
{ op_5039_0_comp_nf, 20537, 0x00000002 }, /* ADD */
{ op_5040_0_comp_nf, 20544, 0x00000000 }, /* ADD */
{ op_5048_0_comp_nf, 20552, 0x00000000 }, /* ADDA */
{ op_5050_0_comp_nf, 20560, 0x00000000 }, /* ADD */
{ op_5058_0_comp_nf, 20568, 0x00000000 }, /* ADD */
{ op_5060_0_comp_nf, 20576, 0x00000000 }, /* ADD */
{ op_5068_0_comp_nf, 20584, 0x00000002 }, /* ADD */
{ op_5070_0_comp_nf, 20592, 0x00000002 }, /* ADD */
{ op_5078_0_comp_nf, 20600, 0x00000002 }, /* ADD */
{ op_5079_0_comp_nf, 20601, 0x00000002 }, /* ADD */
{ op_5080_0_comp_nf, 20608, 0x00000000 }, /* ADD */
{ op_5088_0_comp_nf, 20616, 0x00000000 }, /* ADDA */
{ op_5090_0_comp_nf, 20624, 0x00000000 }, /* ADD */
{ op_5098_0_comp_nf, 20632, 0x00000000 }, /* ADD */
{ op_50a0_0_comp_nf, 20640, 0x00000000 }, /* ADD */
{ op_50a8_0_comp_nf, 20648, 0x00000002 }, /* ADD */
{ op_50b0_0_comp_nf, 20656, 0x00000002 }, /* ADD */
{ op_50b8_0_comp_nf, 20664, 0x00000002 }, /* ADD */
{ op_50b9_0_comp_nf, 20665, 0x00000002 }, /* ADD */
{ op_50c0_0_comp_nf, 20672, 0x00000000 }, /* Scc */
{ op_50c8_0_comp_nf, 20680, 0x00000003 }, /* DBcc */
{ op_50d0_0_comp_nf, 20688, 0x00000000 }, /* Scc */
{ op_50d8_0_comp_nf, 20696, 0x00000000 }, /* Scc */
{ op_50e0_0_comp_nf, 20704, 0x00000000 }, /* Scc */
{ op_50e8_0_comp_nf, 20712, 0x00000002 }, /* Scc */
{ op_50f0_0_comp_nf, 20720, 0x00000002 }, /* Scc */
{ op_50f8_0_comp_nf, 20728, 0x00000002 }, /* Scc */
{ op_50f9_0_comp_nf, 20729, 0x00000002 }, /* Scc */
{ NULL, 20730, 0x00000001 }, /* TRAPcc */
{ NULL, 20731, 0x00000001 }, /* TRAPcc */
{ NULL, 20732, 0x00000001 }, /* TRAPcc */
{ op_5100_0_comp_nf, 20736, 0x00000000 }, /* SUB */
{ op_5110_0_comp_nf, 20752, 0x00000000 }, /* SUB */
{ op_5118_0_comp_nf, 20760, 0x00000000 }, /* SUB */
{ op_5120_0_comp_nf, 20768, 0x00000000 }, /* SUB */
{ op_5128_0_comp_nf, 20776, 0x00000002 }, /* SUB */
{ op_5130_0_comp_nf, 20784, 0x00000002 }, /* SUB */
{ op_5138_0_comp_nf, 20792, 0x00000002 }, /* SUB */
{ op_5139_0_comp_nf, 20793, 0x00000002 }, /* SUB */
{ op_5140_0_comp_nf, 20800, 0x00000000 }, /* SUB */
{ op_5148_0_comp_nf, 20808, 0x00000000 }, /* SUBA */
{ op_5150_0_comp_nf, 20816, 0x00000000 }, /* SUB */
{ op_5158_0_comp_nf, 20824, 0x00000000 }, /* SUB */
{ op_5160_0_comp_nf, 20832, 0x00000000 }, /* SUB */
{ op_5168_0_comp_nf, 20840, 0x00000002 }, /* SUB */
{ op_5170_0_comp_nf, 20848, 0x00000002 }, /* SUB */
{ op_5178_0_comp_nf, 20856, 0x00000002 }, /* SUB */
{ op_5179_0_comp_nf, 20857, 0x00000002 }, /* SUB */
{ op_5180_0_comp_nf, 20864, 0x00000000 }, /* SUB */
{ op_5188_0_comp_nf, 20872, 0x00000000 }, /* SUBA */
{ op_5190_0_comp_nf, 20880, 0x00000000 }, /* SUB */
{ op_5198_0_comp_nf, 20888, 0x00000000 }, /* SUB */
{ op_51a0_0_comp_nf, 20896, 0x00000000 }, /* SUB */
{ op_51a8_0_comp_nf, 20904, 0x00000002 }, /* SUB */
{ op_51b0_0_comp_nf, 20912, 0x00000002 }, /* SUB */
{ op_51b8_0_comp_nf, 20920, 0x00000002 }, /* SUB */
{ op_51b9_0_comp_nf, 20921, 0x00000002 }, /* SUB */
{ op_51c0_0_comp_nf, 20928, 0x00000000 }, /* Scc */
{ op_51c8_0_comp_nf, 20936, 0x00000003 }, /* DBcc */
{ op_51d0_0_comp_nf, 20944, 0x00000000 }, /* Scc */
{ op_51d8_0_comp_nf, 20952, 0x00000000 }, /* Scc */
{ op_51e0_0_comp_nf, 20960, 0x00000000 }, /* Scc */
{ op_51e8_0_comp_nf, 20968, 0x00000002 }, /* Scc */
{ op_51f0_0_comp_nf, 20976, 0x00000002 }, /* Scc */
{ op_51f8_0_comp_nf, 20984, 0x00000002 }, /* Scc */
{ op_51f9_0_comp_nf, 20985, 0x00000002 }, /* Scc */
{ NULL, 20986, 0x00000001 }, /* TRAPcc */
{ NULL, 20987, 0x00000001 }, /* TRAPcc */
{ NULL, 20988, 0x00000001 }, /* TRAPcc */
{ op_52c0_0_comp_nf, 21184, 0x00000000 }, /* Scc */
{ op_52c8_0_comp_nf, 21192, 0x00000003 }, /* DBcc */
{ op_52d0_0_comp_nf, 21200, 0x00000000 }, /* Scc */
{ op_52d8_0_comp_nf, 21208, 0x00000000 }, /* Scc */
{ op_52e0_0_comp_nf, 21216, 0x00000000 }, /* Scc */
{ op_52e8_0_comp_nf, 21224, 0x00000002 }, /* Scc */
{ op_52f0_0_comp_nf, 21232, 0x00000002 }, /* Scc */
{ op_52f8_0_comp_nf, 21240, 0x00000002 }, /* Scc */
{ op_52f9_0_comp_nf, 21241, 0x00000002 }, /* Scc */
{ NULL, 21242, 0x00000001 }, /* TRAPcc */
{ NULL, 21243, 0x00000001 }, /* TRAPcc */
{ NULL, 21244, 0x00000001 }, /* TRAPcc */
{ op_53c0_0_comp_nf, 21440, 0x00000000 }, /* Scc */
{ op_53c8_0_comp_nf, 21448, 0x00000003 }, /* DBcc */
{ op_53d0_0_comp_nf, 21456, 0x00000000 }, /* Scc */
{ op_53d8_0_comp_nf, 21464, 0x00000000 }, /* Scc */
{ op_53e0_0_comp_nf, 21472, 0x00000000 }, /* Scc */
{ op_53e8_0_comp_nf, 21480, 0x00000002 }, /* Scc */
{ op_53f0_0_comp_nf, 21488, 0x00000002 }, /* Scc */
{ op_53f8_0_comp_nf, 21496, 0x00000002 }, /* Scc */
{ op_53f9_0_comp_nf, 21497, 0x00000002 }, /* Scc */
{ NULL, 21498, 0x00000001 }, /* TRAPcc */
{ NULL, 21499, 0x00000001 }, /* TRAPcc */
{ NULL, 21500, 0x00000001 }, /* TRAPcc */
{ op_54c0_0_comp_nf, 21696, 0x00000000 }, /* Scc */
{ op_54c8_0_comp_nf, 21704, 0x00000003 }, /* DBcc */
{ op_54d0_0_comp_nf, 21712, 0x00000000 }, /* Scc */
{ op_54d8_0_comp_nf, 21720, 0x00000000 }, /* Scc */
{ op_54e0_0_comp_nf, 21728, 0x00000000 }, /* Scc */
{ op_54e8_0_comp_nf, 21736, 0x00000002 }, /* Scc */
{ op_54f0_0_comp_nf, 21744, 0x00000002 }, /* Scc */
{ op_54f8_0_comp_nf, 21752, 0x00000002 }, /* Scc */
{ op_54f9_0_comp_nf, 21753, 0x00000002 }, /* Scc */
{ NULL, 21754, 0x00000001 }, /* TRAPcc */
{ NULL, 21755, 0x00000001 }, /* TRAPcc */
{ NULL, 21756, 0x00000001 }, /* TRAPcc */
{ op_55c0_0_comp_nf, 21952, 0x00000000 }, /* Scc */
{ op_55c8_0_comp_nf, 21960, 0x00000003 }, /* DBcc */
{ op_55d0_0_comp_nf, 21968, 0x00000000 }, /* Scc */
{ op_55d8_0_comp_nf, 21976, 0x00000000 }, /* Scc */
{ op_55e0_0_comp_nf, 21984, 0x00000000 }, /* Scc */
{ op_55e8_0_comp_nf, 21992, 0x00000002 }, /* Scc */
{ op_55f0_0_comp_nf, 22000, 0x00000002 }, /* Scc */
{ op_55f8_0_comp_nf, 22008, 0x00000002 }, /* Scc */
{ op_55f9_0_comp_nf, 22009, 0x00000002 }, /* Scc */
{ NULL, 22010, 0x00000001 }, /* TRAPcc */
{ NULL, 22011, 0x00000001 }, /* TRAPcc */
{ NULL, 22012, 0x00000001 }, /* TRAPcc */
{ op_56c0_0_comp_nf, 22208, 0x00000000 }, /* Scc */
{ op_56c8_0_comp_nf, 22216, 0x00000003 }, /* DBcc */
{ op_56d0_0_comp_nf, 22224, 0x00000000 }, /* Scc */
{ op_56d8_0_comp_nf, 22232, 0x00000000 }, /* Scc */
{ op_56e0_0_comp_nf, 22240, 0x00000000 }, /* Scc */
{ op_56e8_0_comp_nf, 22248, 0x00000002 }, /* Scc */
{ op_56f0_0_comp_nf, 22256, 0x00000002 }, /* Scc */
{ op_56f8_0_comp_nf, 22264, 0x00000002 }, /* Scc */
{ op_56f9_0_comp_nf, 22265, 0x00000002 }, /* Scc */
{ NULL, 22266, 0x00000001 }, /* TRAPcc */
{ NULL, 22267, 0x00000001 }, /* TRAPcc */
{ NULL, 22268, 0x00000001 }, /* TRAPcc */
{ op_57c0_0_comp_nf, 22464, 0x00000000 }, /* Scc */
{ op_57c8_0_comp_nf, 22472, 0x00000003 }, /* DBcc */
{ op_57d0_0_comp_nf, 22480, 0x00000000 }, /* Scc */
{ op_57d8_0_comp_nf, 22488, 0x00000000 }, /* Scc */
{ op_57e0_0_comp_nf, 22496, 0x00000000 }, /* Scc */
{ op_57e8_0_comp_nf, 22504, 0x00000002 }, /* Scc */
{ op_57f0_0_comp_nf, 22512, 0x00000002 }, /* Scc */
{ op_57f8_0_comp_nf, 22520, 0x00000002 }, /* Scc */
{ op_57f9_0_comp_nf, 22521, 0x00000002 }, /* Scc */
{ NULL, 22522, 0x00000001 }, /* TRAPcc */
{ NULL, 22523, 0x00000001 }, /* TRAPcc */
{ NULL, 22524, 0x00000001 }, /* TRAPcc */
{ op_58c0_0_comp_nf, 22720, 0x00000000 }, /* Scc */
{ op_58c8_0_comp_nf, 22728, 0x00000003 }, /* DBcc */
{ op_58d0_0_comp_nf, 22736, 0x00000000 }, /* Scc */
{ op_58d8_0_comp_nf, 22744, 0x00000000 }, /* Scc */
{ op_58e0_0_comp_nf, 22752, 0x00000000 }, /* Scc */
{ op_58e8_0_comp_nf, 22760, 0x00000002 }, /* Scc */
{ op_58f0_0_comp_nf, 22768, 0x00000002 }, /* Scc */
{ op_58f8_0_comp_nf, 22776, 0x00000002 }, /* Scc */
{ op_58f9_0_comp_nf, 22777, 0x00000002 }, /* Scc */
{ NULL, 22778, 0x00000001 }, /* TRAPcc */
{ NULL, 22779, 0x00000001 }, /* TRAPcc */
{ NULL, 22780, 0x00000001 }, /* TRAPcc */
{ op_59c0_0_comp_nf, 22976, 0x00000000 }, /* Scc */
{ op_59c8_0_comp_nf, 22984, 0x00000003 }, /* DBcc */
{ op_59d0_0_comp_nf, 22992, 0x00000000 }, /* Scc */
{ op_59d8_0_comp_nf, 23000, 0x00000000 }, /* Scc */
{ op_59e0_0_comp_nf, 23008, 0x00000000 }, /* Scc */
{ op_59e8_0_comp_nf, 23016, 0x00000002 }, /* Scc */
{ op_59f0_0_comp_nf, 23024, 0x00000002 }, /* Scc */
{ op_59f8_0_comp_nf, 23032, 0x00000002 }, /* Scc */
{ op_59f9_0_comp_nf, 23033, 0x00000002 }, /* Scc */
{ NULL, 23034, 0x00000001 }, /* TRAPcc */
{ NULL, 23035, 0x00000001 }, /* TRAPcc */
{ NULL, 23036, 0x00000001 }, /* TRAPcc */
{ op_5ac0_0_comp_nf, 23232, 0x00000000 }, /* Scc */
{ op_5ac8_0_comp_nf, 23240, 0x00000003 }, /* DBcc */
{ op_5ad0_0_comp_nf, 23248, 0x00000000 }, /* Scc */
{ op_5ad8_0_comp_nf, 23256, 0x00000000 }, /* Scc */
{ op_5ae0_0_comp_nf, 23264, 0x00000000 }, /* Scc */
{ op_5ae8_0_comp_nf, 23272, 0x00000002 }, /* Scc */
{ op_5af0_0_comp_nf, 23280, 0x00000002 }, /* Scc */
{ op_5af8_0_comp_nf, 23288, 0x00000002 }, /* Scc */
{ op_5af9_0_comp_nf, 23289, 0x00000002 }, /* Scc */
{ NULL, 23290, 0x00000001 }, /* TRAPcc */
{ NULL, 23291, 0x00000001 }, /* TRAPcc */
{ NULL, 23292, 0x00000001 }, /* TRAPcc */
{ op_5bc0_0_comp_nf, 23488, 0x00000000 }, /* Scc */
{ op_5bc8_0_comp_nf, 23496, 0x00000003 }, /* DBcc */
{ op_5bd0_0_comp_nf, 23504, 0x00000000 }, /* Scc */
{ op_5bd8_0_comp_nf, 23512, 0x00000000 }, /* Scc */
{ op_5be0_0_comp_nf, 23520, 0x00000000 }, /* Scc */
{ op_5be8_0_comp_nf, 23528, 0x00000002 }, /* Scc */
{ op_5bf0_0_comp_nf, 23536, 0x00000002 }, /* Scc */
{ op_5bf8_0_comp_nf, 23544, 0x00000002 }, /* Scc */
{ op_5bf9_0_comp_nf, 23545, 0x00000002 }, /* Scc */
{ NULL, 23546, 0x00000001 }, /* TRAPcc */
{ NULL, 23547, 0x00000001 }, /* TRAPcc */
{ NULL, 23548, 0x00000001 }, /* TRAPcc */
{ op_5cc0_0_comp_nf, 23744, 0x00000000 }, /* Scc */
{ op_5cc8_0_comp_nf, 23752, 0x00000003 }, /* DBcc */
{ op_5cd0_0_comp_nf, 23760, 0x00000000 }, /* Scc */
{ op_5cd8_0_comp_nf, 23768, 0x00000000 }, /* Scc */
{ op_5ce0_0_comp_nf, 23776, 0x00000000 }, /* Scc */
{ op_5ce8_0_comp_nf, 23784, 0x00000002 }, /* Scc */
{ op_5cf0_0_comp_nf, 23792, 0x00000002 }, /* Scc */
{ op_5cf8_0_comp_nf, 23800, 0x00000002 }, /* Scc */
{ op_5cf9_0_comp_nf, 23801, 0x00000002 }, /* Scc */
{ NULL, 23802, 0x00000001 }, /* TRAPcc */
{ NULL, 23803, 0x00000001 }, /* TRAPcc */
{ NULL, 23804, 0x00000001 }, /* TRAPcc */
{ op_5dc0_0_comp_nf, 24000, 0x00000000 }, /* Scc */
{ op_5dc8_0_comp_nf, 24008, 0x00000003 }, /* DBcc */
{ op_5dd0_0_comp_nf, 24016, 0x00000000 }, /* Scc */
{ op_5dd8_0_comp_nf, 24024, 0x00000000 }, /* Scc */
{ op_5de0_0_comp_nf, 24032, 0x00000000 }, /* Scc */
{ op_5de8_0_comp_nf, 24040, 0x00000002 }, /* Scc */
{ op_5df0_0_comp_nf, 24048, 0x00000002 }, /* Scc */
{ op_5df8_0_comp_nf, 24056, 0x00000002 }, /* Scc */
{ op_5df9_0_comp_nf, 24057, 0x00000002 }, /* Scc */
{ NULL, 24058, 0x00000001 }, /* TRAPcc */
{ NULL, 24059, 0x00000001 }, /* TRAPcc */
{ NULL, 24060, 0x00000001 }, /* TRAPcc */
{ op_5ec0_0_comp_nf, 24256, 0x00000000 }, /* Scc */
{ op_5ec8_0_comp_nf, 24264, 0x00000003 }, /* DBcc */
{ op_5ed0_0_comp_nf, 24272, 0x00000000 }, /* Scc */
{ op_5ed8_0_comp_nf, 24280, 0x00000000 }, /* Scc */
{ op_5ee0_0_comp_nf, 24288, 0x00000000 }, /* Scc */
{ op_5ee8_0_comp_nf, 24296, 0x00000002 }, /* Scc */
{ op_5ef0_0_comp_nf, 24304, 0x00000002 }, /* Scc */
{ op_5ef8_0_comp_nf, 24312, 0x00000002 }, /* Scc */
{ op_5ef9_0_comp_nf, 24313, 0x00000002 }, /* Scc */
{ NULL, 24314, 0x00000001 }, /* TRAPcc */
{ NULL, 24315, 0x00000001 }, /* TRAPcc */
{ NULL, 24316, 0x00000001 }, /* TRAPcc */
{ op_5fc0_0_comp_nf, 24512, 0x00000000 }, /* Scc */
{ op_5fc8_0_comp_nf, 24520, 0x00000003 }, /* DBcc */
{ op_5fd0_0_comp_nf, 24528, 0x00000000 }, /* Scc */
{ op_5fd8_0_comp_nf, 24536, 0x00000000 }, /* Scc */
{ op_5fe0_0_comp_nf, 24544, 0x00000000 }, /* Scc */
{ op_5fe8_0_comp_nf, 24552, 0x00000002 }, /* Scc */
{ op_5ff0_0_comp_nf, 24560, 0x00000002 }, /* Scc */
{ op_5ff8_0_comp_nf, 24568, 0x00000002 }, /* Scc */
{ op_5ff9_0_comp_nf, 24569, 0x00000002 }, /* Scc */
{ NULL, 24570, 0x00000001 }, /* TRAPcc */
{ NULL, 24571, 0x00000001 }, /* TRAPcc */
{ NULL, 24572, 0x00000001 }, /* TRAPcc */
{ op_6000_0_comp_nf, 24576, 0x00000012 }, /* Bcc */
{ op_6001_0_comp_nf, 24577, 0x00000010 }, /* Bcc */
{ op_60ff_0_comp_nf, 24831, 0x00000012 }, /* Bcc */
{ op_6100_0_comp_nf, 24832, 0x00000012 }, /* BSR */
{ op_6101_0_comp_nf, 24833, 0x00000010 }, /* BSR */
{ op_61ff_0_comp_nf, 25087, 0x00000012 }, /* BSR */
{ op_6200_0_comp_nf, 25088, 0x00000003 }, /* Bcc */
{ op_6201_0_comp_nf, 25089, 0x00000001 }, /* Bcc */
{ op_62ff_0_comp_nf, 25343, 0x00000003 }, /* Bcc */
{ op_6300_0_comp_nf, 25344, 0x00000003 }, /* Bcc */
{ op_6301_0_comp_nf, 25345, 0x00000001 }, /* Bcc */
{ op_63ff_0_comp_nf, 25599, 0x00000003 }, /* Bcc */
{ op_6400_0_comp_nf, 25600, 0x00000003 }, /* Bcc */
{ op_6401_0_comp_nf, 25601, 0x00000001 }, /* Bcc */
{ op_64ff_0_comp_nf, 25855, 0x00000003 }, /* Bcc */
{ op_6500_0_comp_nf, 25856, 0x00000003 }, /* Bcc */
{ op_6501_0_comp_nf, 25857, 0x00000001 }, /* Bcc */
{ op_65ff_0_comp_nf, 26111, 0x00000003 }, /* Bcc */
{ op_6600_0_comp_nf, 26112, 0x00000003 }, /* Bcc */
{ op_6601_0_comp_nf, 26113, 0x00000001 }, /* Bcc */
{ op_66ff_0_comp_nf, 26367, 0x00000003 }, /* Bcc */
{ op_6700_0_comp_nf, 26368, 0x00000003 }, /* Bcc */
{ op_6701_0_comp_nf, 26369, 0x00000001 }, /* Bcc */
{ op_67ff_0_comp_nf, 26623, 0x00000003 }, /* Bcc */
{ op_6800_0_comp_nf, 26624, 0x00000003 }, /* Bcc */
{ op_6801_0_comp_nf, 26625, 0x00000001 }, /* Bcc */
{ op_68ff_0_comp_nf, 26879, 0x00000003 }, /* Bcc */
{ op_6900_0_comp_nf, 26880, 0x00000003 }, /* Bcc */
{ op_6901_0_comp_nf, 26881, 0x00000001 }, /* Bcc */
{ op_69ff_0_comp_nf, 27135, 0x00000003 }, /* Bcc */
{ op_6a00_0_comp_nf, 27136, 0x00000003 }, /* Bcc */
{ op_6a01_0_comp_nf, 27137, 0x00000001 }, /* Bcc */
{ op_6aff_0_comp_nf, 27391, 0x00000003 }, /* Bcc */
{ op_6b00_0_comp_nf, 27392, 0x00000003 }, /* Bcc */
{ op_6b01_0_comp_nf, 27393, 0x00000001 }, /* Bcc */
{ op_6bff_0_comp_nf, 27647, 0x00000003 }, /* Bcc */
{ op_6c00_0_comp_nf, 27648, 0x00000003 }, /* Bcc */
{ op_6c01_0_comp_nf, 27649, 0x00000001 }, /* Bcc */
{ op_6cff_0_comp_nf, 27903, 0x00000003 }, /* Bcc */
{ op_6d00_0_comp_nf, 27904, 0x00000003 }, /* Bcc */
{ op_6d01_0_comp_nf, 27905, 0x00000001 }, /* Bcc */
{ op_6dff_0_comp_nf, 28159, 0x00000003 }, /* Bcc */
{ op_6e00_0_comp_nf, 28160, 0x00000003 }, /* Bcc */
{ op_6e01_0_comp_nf, 28161, 0x00000001 }, /* Bcc */
{ op_6eff_0_comp_nf, 28415, 0x00000003 }, /* Bcc */
{ op_6f00_0_comp_nf, 28416, 0x00000003 }, /* Bcc */
{ op_6f01_0_comp_nf, 28417, 0x00000001 }, /* Bcc */
{ op_6fff_0_comp_nf, 28671, 0x00000003 }, /* Bcc */
{ op_7000_0_comp_nf, 28672, 0x00000000 }, /* MOVE */
{ op_8000_0_comp_nf, 32768, 0x00000000 }, /* OR */
{ op_8010_0_comp_nf, 32784, 0x00000000 }, /* OR */
{ op_8018_0_comp_nf, 32792, 0x00000000 }, /* OR */
{ op_8020_0_comp_nf, 32800, 0x00000000 }, /* OR */
{ op_8028_0_comp_nf, 32808, 0x00000002 }, /* OR */
{ op_8030_0_comp_nf, 32816, 0x00000002 }, /* OR */
{ op_8038_0_comp_nf, 32824, 0x00000002 }, /* OR */
{ op_8039_0_comp_nf, 32825, 0x00000002 }, /* OR */
{ op_803a_0_comp_nf, 32826, 0x00000002 }, /* OR */
{ op_803b_0_comp_nf, 32827, 0x00000002 }, /* OR */
{ op_803c_0_comp_nf, 32828, 0x00000002 }, /* OR */
{ op_8040_0_comp_nf, 32832, 0x00000000 }, /* OR */
{ op_8050_0_comp_nf, 32848, 0x00000000 }, /* OR */
{ op_8058_0_comp_nf, 32856, 0x00000000 }, /* OR */
{ op_8060_0_comp_nf, 32864, 0x00000000 }, /* OR */
{ op_8068_0_comp_nf, 32872, 0x00000002 }, /* OR */
{ op_8070_0_comp_nf, 32880, 0x00000002 }, /* OR */
{ op_8078_0_comp_nf, 32888, 0x00000002 }, /* OR */
{ op_8079_0_comp_nf, 32889, 0x00000002 }, /* OR */
{ op_807a_0_comp_nf, 32890, 0x00000002 }, /* OR */
{ op_807b_0_comp_nf, 32891, 0x00000002 }, /* OR */
{ op_807c_0_comp_nf, 32892, 0x00000002 }, /* OR */
{ op_8080_0_comp_nf, 32896, 0x00000000 }, /* OR */
{ op_8090_0_comp_nf, 32912, 0x00000000 }, /* OR */
{ op_8098_0_comp_nf, 32920, 0x00000000 }, /* OR */
{ op_80a0_0_comp_nf, 32928, 0x00000000 }, /* OR */
{ op_80a8_0_comp_nf, 32936, 0x00000002 }, /* OR */
{ op_80b0_0_comp_nf, 32944, 0x00000002 }, /* OR */
{ op_80b8_0_comp_nf, 32952, 0x00000002 }, /* OR */
{ op_80b9_0_comp_nf, 32953, 0x00000002 }, /* OR */
{ op_80ba_0_comp_nf, 32954, 0x00000002 }, /* OR */
{ op_80bb_0_comp_nf, 32955, 0x00000002 }, /* OR */
{ op_80bc_0_comp_nf, 32956, 0x00000002 }, /* OR */
{ op_80c0_0_comp_nf, 32960, 0x00000000 }, /* DIVU */
{ op_80d0_0_comp_nf, 32976, 0x00000000 }, /* DIVU */
{ op_80d8_0_comp_nf, 32984, 0x00000000 }, /* DIVU */
{ op_80e0_0_comp_nf, 32992, 0x00000000 }, /* DIVU */
{ op_80e8_0_comp_nf, 33000, 0x00000002 }, /* DIVU */
{ op_80f0_0_comp_nf, 33008, 0x00000002 }, /* DIVU */
{ op_80f8_0_comp_nf, 33016, 0x00000002 }, /* DIVU */
{ op_80f9_0_comp_nf, 33017, 0x00000002 }, /* DIVU */
{ op_80fa_0_comp_nf, 33018, 0x00000002 }, /* DIVU */
{ op_80fb_0_comp_nf, 33019, 0x00000002 }, /* DIVU */
{ op_80fc_0_comp_nf, 33020, 0x00000002 }, /* DIVU */
#ifdef CPU_AARCH64
{ op_8100_0_comp_nf, 33024, 0x00000008 }, /* SBCD */
#else
{ NULL, 33024, 0x00000000 }, /* SBCD */
#endif
#ifdef CPU_AARCH64
{ op_8108_0_comp_nf, 33032, 0x00000008 }, /* SBCD */
#else
{ NULL, 33032, 0x00000000 }, /* SBCD */
#endif
{ op_8110_0_comp_nf, 33040, 0x00000000 }, /* OR */
{ op_8118_0_comp_nf, 33048, 0x00000000 }, /* OR */
{ op_8120_0_comp_nf, 33056, 0x00000000 }, /* OR */
{ op_8128_0_comp_nf, 33064, 0x00000002 }, /* OR */
{ op_8130_0_comp_nf, 33072, 0x00000002 }, /* OR */
{ op_8138_0_comp_nf, 33080, 0x00000002 }, /* OR */
{ op_8139_0_comp_nf, 33081, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_8140_0_comp_nf, 33088, 0x00000002 }, /* PACK */
#else
{ NULL, 33088, 0x00000000 }, /* PACK */
#endif
#ifdef CPU_AARCH64
{ op_8148_0_comp_nf, 33096, 0x00000002 }, /* PACK */
#else
{ NULL, 33096, 0x00000000 }, /* PACK */
#endif
{ op_8150_0_comp_nf, 33104, 0x00000000 }, /* OR */
{ op_8158_0_comp_nf, 33112, 0x00000000 }, /* OR */
{ op_8160_0_comp_nf, 33120, 0x00000000 }, /* OR */
{ op_8168_0_comp_nf, 33128, 0x00000002 }, /* OR */
{ op_8170_0_comp_nf, 33136, 0x00000002 }, /* OR */
{ op_8178_0_comp_nf, 33144, 0x00000002 }, /* OR */
{ op_8179_0_comp_nf, 33145, 0x00000002 }, /* OR */
#ifdef CPU_AARCH64
{ op_8180_0_comp_nf, 33152, 0x00000002 }, /* UNPK */
#else
{ NULL, 33152, 0x00000000 }, /* UNPK */
#endif
#ifdef CPU_AARCH64
{ op_8188_0_comp_nf, 33160, 0x00000002 }, /* UNPK */
#else
{ NULL, 33160, 0x00000000 }, /* UNPK */
#endif
{ op_8190_0_comp_nf, 33168, 0x00000000 }, /* OR */
{ op_8198_0_comp_nf, 33176, 0x00000000 }, /* OR */
{ op_81a0_0_comp_nf, 33184, 0x00000000 }, /* OR */
{ op_81a8_0_comp_nf, 33192, 0x00000002 }, /* OR */
{ op_81b0_0_comp_nf, 33200, 0x00000002 }, /* OR */
{ op_81b8_0_comp_nf, 33208, 0x00000002 }, /* OR */
{ op_81b9_0_comp_nf, 33209, 0x00000002 }, /* OR */
{ op_81c0_0_comp_nf, 33216, 0x00000000 }, /* DIVS */
{ op_81d0_0_comp_nf, 33232, 0x00000000 }, /* DIVS */
{ op_81d8_0_comp_nf, 33240, 0x00000000 }, /* DIVS */
{ op_81e0_0_comp_nf, 33248, 0x00000000 }, /* DIVS */
{ op_81e8_0_comp_nf, 33256, 0x00000002 }, /* DIVS */
{ op_81f0_0_comp_nf, 33264, 0x00000002 }, /* DIVS */
{ op_81f8_0_comp_nf, 33272, 0x00000002 }, /* DIVS */
{ op_81f9_0_comp_nf, 33273, 0x00000002 }, /* DIVS */
{ op_81fa_0_comp_nf, 33274, 0x00000002 }, /* DIVS */
{ op_81fb_0_comp_nf, 33275, 0x00000002 }, /* DIVS */
{ op_81fc_0_comp_nf, 33276, 0x00000002 }, /* DIVS */
{ op_9000_0_comp_nf, 36864, 0x00000000 }, /* SUB */
{ op_9010_0_comp_nf, 36880, 0x00000000 }, /* SUB */
{ op_9018_0_comp_nf, 36888, 0x00000000 }, /* SUB */
{ op_9020_0_comp_nf, 36896, 0x00000000 }, /* SUB */
{ op_9028_0_comp_nf, 36904, 0x00000002 }, /* SUB */
{ op_9030_0_comp_nf, 36912, 0x00000002 }, /* SUB */
{ op_9038_0_comp_nf, 36920, 0x00000002 }, /* SUB */
{ op_9039_0_comp_nf, 36921, 0x00000002 }, /* SUB */
{ op_903a_0_comp_nf, 36922, 0x00000002 }, /* SUB */
{ op_903b_0_comp_nf, 36923, 0x00000002 }, /* SUB */
{ op_903c_0_comp_nf, 36924, 0x00000002 }, /* SUB */
{ op_9040_0_comp_nf, 36928, 0x00000000 }, /* SUB */
{ op_9048_0_comp_nf, 36936, 0x00000000 }, /* SUB */
{ op_9050_0_comp_nf, 36944, 0x00000000 }, /* SUB */
{ op_9058_0_comp_nf, 36952, 0x00000000 }, /* SUB */
{ op_9060_0_comp_nf, 36960, 0x00000000 }, /* SUB */
{ op_9068_0_comp_nf, 36968, 0x00000002 }, /* SUB */
{ op_9070_0_comp_nf, 36976, 0x00000002 }, /* SUB */
{ op_9078_0_comp_nf, 36984, 0x00000002 }, /* SUB */
{ op_9079_0_comp_nf, 36985, 0x00000002 }, /* SUB */
{ op_907a_0_comp_nf, 36986, 0x00000002 }, /* SUB */
{ op_907b_0_comp_nf, 36987, 0x00000002 }, /* SUB */
{ op_907c_0_comp_nf, 36988, 0x00000002 }, /* SUB */
{ op_9080_0_comp_nf, 36992, 0x00000000 }, /* SUB */
{ op_9088_0_comp_nf, 37000, 0x00000000 }, /* SUB */
{ op_9090_0_comp_nf, 37008, 0x00000000 }, /* SUB */
{ op_9098_0_comp_nf, 37016, 0x00000000 }, /* SUB */
{ op_90a0_0_comp_nf, 37024, 0x00000000 }, /* SUB */
{ op_90a8_0_comp_nf, 37032, 0x00000002 }, /* SUB */
{ op_90b0_0_comp_nf, 37040, 0x00000002 }, /* SUB */
{ op_90b8_0_comp_nf, 37048, 0x00000002 }, /* SUB */
{ op_90b9_0_comp_nf, 37049, 0x00000002 }, /* SUB */
{ op_90ba_0_comp_nf, 37050, 0x00000002 }, /* SUB */
{ op_90bb_0_comp_nf, 37051, 0x00000002 }, /* SUB */
{ op_90bc_0_comp_nf, 37052, 0x00000002 }, /* SUB */
{ op_90c0_0_comp_nf, 37056, 0x00000000 }, /* SUBA */
{ op_90c8_0_comp_nf, 37064, 0x00000000 }, /* SUBA */
{ op_90d0_0_comp_nf, 37072, 0x00000000 }, /* SUBA */
{ op_90d8_0_comp_nf, 37080, 0x00000000 }, /* SUBA */
{ op_90e0_0_comp_nf, 37088, 0x00000000 }, /* SUBA */
{ op_90e8_0_comp_nf, 37096, 0x00000002 }, /* SUBA */
{ op_90f0_0_comp_nf, 37104, 0x00000002 }, /* SUBA */
{ op_90f8_0_comp_nf, 37112, 0x00000002 }, /* SUBA */
{ op_90f9_0_comp_nf, 37113, 0x00000002 }, /* SUBA */
{ op_90fa_0_comp_nf, 37114, 0x00000002 }, /* SUBA */
{ op_90fb_0_comp_nf, 37115, 0x00000002 }, /* SUBA */
{ op_90fc_0_comp_nf, 37116, 0x00000002 }, /* SUBA */
{ op_9100_0_comp_nf, 37120, 0x00000008 }, /* SUBX */
{ op_9108_0_comp_nf, 37128, 0x00000008 }, /* SUBX */
{ op_9110_0_comp_nf, 37136, 0x00000000 }, /* SUB */
{ op_9118_0_comp_nf, 37144, 0x00000000 }, /* SUB */
{ op_9120_0_comp_nf, 37152, 0x00000000 }, /* SUB */
{ op_9128_0_comp_nf, 37160, 0x00000002 }, /* SUB */
{ op_9130_0_comp_nf, 37168, 0x00000002 }, /* SUB */
{ op_9138_0_comp_nf, 37176, 0x00000002 }, /* SUB */
{ op_9139_0_comp_nf, 37177, 0x00000002 }, /* SUB */
{ op_9140_0_comp_nf, 37184, 0x00000008 }, /* SUBX */
{ op_9148_0_comp_nf, 37192, 0x00000008 }, /* SUBX */
{ op_9150_0_comp_nf, 37200, 0x00000000 }, /* SUB */
{ op_9158_0_comp_nf, 37208, 0x00000000 }, /* SUB */
{ op_9160_0_comp_nf, 37216, 0x00000000 }, /* SUB */
{ op_9168_0_comp_nf, 37224, 0x00000002 }, /* SUB */
{ op_9170_0_comp_nf, 37232, 0x00000002 }, /* SUB */
{ op_9178_0_comp_nf, 37240, 0x00000002 }, /* SUB */
{ op_9179_0_comp_nf, 37241, 0x00000002 }, /* SUB */
{ op_9180_0_comp_nf, 37248, 0x00000008 }, /* SUBX */
{ op_9188_0_comp_nf, 37256, 0x00000008 }, /* SUBX */
{ op_9190_0_comp_nf, 37264, 0x00000000 }, /* SUB */
{ op_9198_0_comp_nf, 37272, 0x00000000 }, /* SUB */
{ op_91a0_0_comp_nf, 37280, 0x00000000 }, /* SUB */
{ op_91a8_0_comp_nf, 37288, 0x00000002 }, /* SUB */
{ op_91b0_0_comp_nf, 37296, 0x00000002 }, /* SUB */
{ op_91b8_0_comp_nf, 37304, 0x00000002 }, /* SUB */
{ op_91b9_0_comp_nf, 37305, 0x00000002 }, /* SUB */
{ op_91c0_0_comp_nf, 37312, 0x00000000 }, /* SUBA */
{ op_91c8_0_comp_nf, 37320, 0x00000000 }, /* SUBA */
{ op_91d0_0_comp_nf, 37328, 0x00000000 }, /* SUBA */
{ op_91d8_0_comp_nf, 37336, 0x00000000 }, /* SUBA */
{ op_91e0_0_comp_nf, 37344, 0x00000000 }, /* SUBA */
{ op_91e8_0_comp_nf, 37352, 0x00000002 }, /* SUBA */
{ op_91f0_0_comp_nf, 37360, 0x00000002 }, /* SUBA */
{ op_91f8_0_comp_nf, 37368, 0x00000002 }, /* SUBA */
{ op_91f9_0_comp_nf, 37369, 0x00000002 }, /* SUBA */
{ op_91fa_0_comp_nf, 37370, 0x00000002 }, /* SUBA */
{ op_91fb_0_comp_nf, 37371, 0x00000002 }, /* SUBA */
{ op_91fc_0_comp_nf, 37372, 0x00000002 }, /* SUBA */
{ op_b000_0_comp_nf, 45056, 0x00000000 }, /* CMP */
{ op_b010_0_comp_nf, 45072, 0x00000000 }, /* CMP */
{ op_b018_0_comp_nf, 45080, 0x00000000 }, /* CMP */
{ op_b020_0_comp_nf, 45088, 0x00000000 }, /* CMP */
{ op_b028_0_comp_nf, 45096, 0x00000002 }, /* CMP */
{ op_b030_0_comp_nf, 45104, 0x00000002 }, /* CMP */
{ op_b038_0_comp_nf, 45112, 0x00000002 }, /* CMP */
{ op_b039_0_comp_nf, 45113, 0x00000002 }, /* CMP */
{ op_b03a_0_comp_nf, 45114, 0x00000002 }, /* CMP */
{ op_b03b_0_comp_nf, 45115, 0x00000002 }, /* CMP */
{ op_b03c_0_comp_nf, 45116, 0x00000002 }, /* CMP */
{ op_b040_0_comp_nf, 45120, 0x00000000 }, /* CMP */
{ op_b048_0_comp_nf, 45128, 0x00000000 }, /* CMP */
{ op_b050_0_comp_nf, 45136, 0x00000000 }, /* CMP */
{ op_b058_0_comp_nf, 45144, 0x00000000 }, /* CMP */
{ op_b060_0_comp_nf, 45152, 0x00000000 }, /* CMP */
{ op_b068_0_comp_nf, 45160, 0x00000002 }, /* CMP */
{ op_b070_0_comp_nf, 45168, 0x00000002 }, /* CMP */
{ op_b078_0_comp_nf, 45176, 0x00000002 }, /* CMP */
{ op_b079_0_comp_nf, 45177, 0x00000002 }, /* CMP */
{ op_b07a_0_comp_nf, 45178, 0x00000002 }, /* CMP */
{ op_b07b_0_comp_nf, 45179, 0x00000002 }, /* CMP */
{ op_b07c_0_comp_nf, 45180, 0x00000002 }, /* CMP */
{ op_b080_0_comp_nf, 45184, 0x00000000 }, /* CMP */
{ op_b088_0_comp_nf, 45192, 0x00000000 }, /* CMP */
{ op_b090_0_comp_nf, 45200, 0x00000000 }, /* CMP */
{ op_b098_0_comp_nf, 45208, 0x00000000 }, /* CMP */
{ op_b0a0_0_comp_nf, 45216, 0x00000000 }, /* CMP */
{ op_b0a8_0_comp_nf, 45224, 0x00000002 }, /* CMP */
{ op_b0b0_0_comp_nf, 45232, 0x00000002 }, /* CMP */
{ op_b0b8_0_comp_nf, 45240, 0x00000002 }, /* CMP */
{ op_b0b9_0_comp_nf, 45241, 0x00000002 }, /* CMP */
{ op_b0ba_0_comp_nf, 45242, 0x00000002 }, /* CMP */
{ op_b0bb_0_comp_nf, 45243, 0x00000002 }, /* CMP */
{ op_b0bc_0_comp_nf, 45244, 0x00000002 }, /* CMP */
{ op_b0c0_0_comp_nf, 45248, 0x00000000 }, /* CMPA */
{ op_b0c8_0_comp_nf, 45256, 0x00000000 }, /* CMPA */
{ op_b0d0_0_comp_nf, 45264, 0x00000000 }, /* CMPA */
{ op_b0d8_0_comp_nf, 45272, 0x00000000 }, /* CMPA */
{ op_b0e0_0_comp_nf, 45280, 0x00000000 }, /* CMPA */
{ op_b0e8_0_comp_nf, 45288, 0x00000002 }, /* CMPA */
{ op_b0f0_0_comp_nf, 45296, 0x00000002 }, /* CMPA */
{ op_b0f8_0_comp_nf, 45304, 0x00000002 }, /* CMPA */
{ op_b0f9_0_comp_nf, 45305, 0x00000002 }, /* CMPA */
{ op_b0fa_0_comp_nf, 45306, 0x00000002 }, /* CMPA */
{ op_b0fb_0_comp_nf, 45307, 0x00000002 }, /* CMPA */
{ op_b0fc_0_comp_nf, 45308, 0x00000002 }, /* CMPA */
{ op_b100_0_comp_nf, 45312, 0x00000000 }, /* EOR */
{ op_b108_0_comp_nf, 45320, 0x00000000 }, /* CMPM */
{ op_b110_0_comp_nf, 45328, 0x00000000 }, /* EOR */
{ op_b118_0_comp_nf, 45336, 0x00000000 }, /* EOR */
{ op_b120_0_comp_nf, 45344, 0x00000000 }, /* EOR */
{ op_b128_0_comp_nf, 45352, 0x00000002 }, /* EOR */
{ op_b130_0_comp_nf, 45360, 0x00000002 }, /* EOR */
{ op_b138_0_comp_nf, 45368, 0x00000002 }, /* EOR */
{ op_b139_0_comp_nf, 45369, 0x00000002 }, /* EOR */
{ op_b140_0_comp_nf, 45376, 0x00000000 }, /* EOR */
{ op_b148_0_comp_nf, 45384, 0x00000000 }, /* CMPM */
{ op_b150_0_comp_nf, 45392, 0x00000000 }, /* EOR */
{ op_b158_0_comp_nf, 45400, 0x00000000 }, /* EOR */
{ op_b160_0_comp_nf, 45408, 0x00000000 }, /* EOR */
{ op_b168_0_comp_nf, 45416, 0x00000002 }, /* EOR */
{ op_b170_0_comp_nf, 45424, 0x00000002 }, /* EOR */
{ op_b178_0_comp_nf, 45432, 0x00000002 }, /* EOR */
{ op_b179_0_comp_nf, 45433, 0x00000002 }, /* EOR */
{ op_b180_0_comp_nf, 45440, 0x00000000 }, /* EOR */
{ op_b188_0_comp_nf, 45448, 0x00000000 }, /* CMPM */
{ op_b190_0_comp_nf, 45456, 0x00000000 }, /* EOR */
{ op_b198_0_comp_nf, 45464, 0x00000000 }, /* EOR */
{ op_b1a0_0_comp_nf, 45472, 0x00000000 }, /* EOR */
{ op_b1a8_0_comp_nf, 45480, 0x00000002 }, /* EOR */
{ op_b1b0_0_comp_nf, 45488, 0x00000002 }, /* EOR */
{ op_b1b8_0_comp_nf, 45496, 0x00000002 }, /* EOR */
{ op_b1b9_0_comp_nf, 45497, 0x00000002 }, /* EOR */
{ op_b1c0_0_comp_nf, 45504, 0x00000000 }, /* CMPA */
{ op_b1c8_0_comp_nf, 45512, 0x00000000 }, /* CMPA */
{ op_b1d0_0_comp_nf, 45520, 0x00000000 }, /* CMPA */
{ op_b1d8_0_comp_nf, 45528, 0x00000000 }, /* CMPA */
{ op_b1e0_0_comp_nf, 45536, 0x00000000 }, /* CMPA */
{ op_b1e8_0_comp_nf, 45544, 0x00000002 }, /* CMPA */
{ op_b1f0_0_comp_nf, 45552, 0x00000002 }, /* CMPA */
{ op_b1f8_0_comp_nf, 45560, 0x00000002 }, /* CMPA */
{ op_b1f9_0_comp_nf, 45561, 0x00000002 }, /* CMPA */
{ op_b1fa_0_comp_nf, 45562, 0x00000002 }, /* CMPA */
{ op_b1fb_0_comp_nf, 45563, 0x00000002 }, /* CMPA */
{ op_b1fc_0_comp_nf, 45564, 0x00000002 }, /* CMPA */
{ op_c000_0_comp_nf, 49152, 0x00000000 }, /* AND */
{ op_c010_0_comp_nf, 49168, 0x00000000 }, /* AND */
{ op_c018_0_comp_nf, 49176, 0x00000000 }, /* AND */
{ op_c020_0_comp_nf, 49184, 0x00000000 }, /* AND */
{ op_c028_0_comp_nf, 49192, 0x00000002 }, /* AND */
{ op_c030_0_comp_nf, 49200, 0x00000002 }, /* AND */
{ op_c038_0_comp_nf, 49208, 0x00000002 }, /* AND */
{ op_c039_0_comp_nf, 49209, 0x00000002 }, /* AND */
{ op_c03a_0_comp_nf, 49210, 0x00000002 }, /* AND */
{ op_c03b_0_comp_nf, 49211, 0x00000002 }, /* AND */
{ op_c03c_0_comp_nf, 49212, 0x00000002 }, /* AND */
{ op_c040_0_comp_nf, 49216, 0x00000000 }, /* AND */
{ op_c050_0_comp_nf, 49232, 0x00000000 }, /* AND */
{ op_c058_0_comp_nf, 49240, 0x00000000 }, /* AND */
{ op_c060_0_comp_nf, 49248, 0x00000000 }, /* AND */
{ op_c068_0_comp_nf, 49256, 0x00000002 }, /* AND */
{ op_c070_0_comp_nf, 49264, 0x00000002 }, /* AND */
{ op_c078_0_comp_nf, 49272, 0x00000002 }, /* AND */
{ op_c079_0_comp_nf, 49273, 0x00000002 }, /* AND */
{ op_c07a_0_comp_nf, 49274, 0x00000002 }, /* AND */
{ op_c07b_0_comp_nf, 49275, 0x00000002 }, /* AND */
{ op_c07c_0_comp_nf, 49276, 0x00000002 }, /* AND */
{ op_c080_0_comp_nf, 49280, 0x00000000 }, /* AND */
{ op_c090_0_comp_nf, 49296, 0x00000000 }, /* AND */
{ op_c098_0_comp_nf, 49304, 0x00000000 }, /* AND */
{ op_c0a0_0_comp_nf, 49312, 0x00000000 }, /* AND */
{ op_c0a8_0_comp_nf, 49320, 0x00000002 }, /* AND */
{ op_c0b0_0_comp_nf, 49328, 0x00000002 }, /* AND */
{ op_c0b8_0_comp_nf, 49336, 0x00000002 }, /* AND */
{ op_c0b9_0_comp_nf, 49337, 0x00000002 }, /* AND */
{ op_c0ba_0_comp_nf, 49338, 0x00000002 }, /* AND */
{ op_c0bb_0_comp_nf, 49339, 0x00000002 }, /* AND */
{ op_c0bc_0_comp_nf, 49340, 0x00000002 }, /* AND */
{ op_c0c0_0_comp_nf, 49344, 0x00000000 }, /* MULU */
{ op_c0d0_0_comp_nf, 49360, 0x00000000 }, /* MULU */
{ op_c0d8_0_comp_nf, 49368, 0x00000000 }, /* MULU */
{ op_c0e0_0_comp_nf, 49376, 0x00000000 }, /* MULU */
{ op_c0e8_0_comp_nf, 49384, 0x00000002 }, /* MULU */
{ op_c0f0_0_comp_nf, 49392, 0x00000002 }, /* MULU */
{ op_c0f8_0_comp_nf, 49400, 0x00000002 }, /* MULU */
{ op_c0f9_0_comp_nf, 49401, 0x00000002 }, /* MULU */
{ op_c0fa_0_comp_nf, 49402, 0x00000002 }, /* MULU */
{ op_c0fb_0_comp_nf, 49403, 0x00000002 }, /* MULU */
{ op_c0fc_0_comp_nf, 49404, 0x00000002 }, /* MULU */
#ifdef CPU_AARCH64
{ op_c100_0_comp_nf, 49408, 0x00000008 }, /* ABCD */
#else
{ NULL, 49408, 0x00000000 }, /* ABCD */
#endif
#ifdef CPU_AARCH64
{ op_c108_0_comp_nf, 49416, 0x00000008 }, /* ABCD */
#else
{ NULL, 49416, 0x00000000 }, /* ABCD */
#endif
{ op_c110_0_comp_nf, 49424, 0x00000000 }, /* AND */
{ op_c118_0_comp_nf, 49432, 0x00000000 }, /* AND */
{ op_c120_0_comp_nf, 49440, 0x00000000 }, /* AND */
{ op_c128_0_comp_nf, 49448, 0x00000002 }, /* AND */
{ op_c130_0_comp_nf, 49456, 0x00000002 }, /* AND */
{ op_c138_0_comp_nf, 49464, 0x00000002 }, /* AND */
{ op_c139_0_comp_nf, 49465, 0x00000002 }, /* AND */
{ op_c140_0_comp_nf, 49472, 0x00000000 }, /* EXG */
{ op_c148_0_comp_nf, 49480, 0x00000000 }, /* EXG */
{ op_c150_0_comp_nf, 49488, 0x00000000 }, /* AND */
{ op_c158_0_comp_nf, 49496, 0x00000000 }, /* AND */
{ op_c160_0_comp_nf, 49504, 0x00000000 }, /* AND */
{ op_c168_0_comp_nf, 49512, 0x00000002 }, /* AND */
{ op_c170_0_comp_nf, 49520, 0x00000002 }, /* AND */
{ op_c178_0_comp_nf, 49528, 0x00000002 }, /* AND */
{ op_c179_0_comp_nf, 49529, 0x00000002 }, /* AND */
{ op_c188_0_comp_nf, 49544, 0x00000000 }, /* EXG */
{ op_c190_0_comp_nf, 49552, 0x00000000 }, /* AND */
{ op_c198_0_comp_nf, 49560, 0x00000000 }, /* AND */
{ op_c1a0_0_comp_nf, 49568, 0x00000000 }, /* AND */
{ op_c1a8_0_comp_nf, 49576, 0x00000002 }, /* AND */
{ op_c1b0_0_comp_nf, 49584, 0x00000002 }, /* AND */
{ op_c1b8_0_comp_nf, 49592, 0x00000002 }, /* AND */
{ op_c1b9_0_comp_nf, 49593, 0x00000002 }, /* AND */
{ op_c1c0_0_comp_nf, 49600, 0x00000000 }, /* MULS */
{ op_c1d0_0_comp_nf, 49616, 0x00000000 }, /* MULS */
{ op_c1d8_0_comp_nf, 49624, 0x00000000 }, /* MULS */
{ op_c1e0_0_comp_nf, 49632, 0x00000000 }, /* MULS */
{ op_c1e8_0_comp_nf, 49640, 0x00000002 }, /* MULS */
{ op_c1f0_0_comp_nf, 49648, 0x00000002 }, /* MULS */
{ op_c1f8_0_comp_nf, 49656, 0x00000002 }, /* MULS */
{ op_c1f9_0_comp_nf, 49657, 0x00000002 }, /* MULS */
{ op_c1fa_0_comp_nf, 49658, 0x00000002 }, /* MULS */
{ op_c1fb_0_comp_nf, 49659, 0x00000002 }, /* MULS */
{ op_c1fc_0_comp_nf, 49660, 0x00000002 }, /* MULS */
{ op_d000_0_comp_nf, 53248, 0x00000000 }, /* ADD */
{ op_d010_0_comp_nf, 53264, 0x00000000 }, /* ADD */
{ op_d018_0_comp_nf, 53272, 0x00000000 }, /* ADD */
{ op_d020_0_comp_nf, 53280, 0x00000000 }, /* ADD */
{ op_d028_0_comp_nf, 53288, 0x00000002 }, /* ADD */
{ op_d030_0_comp_nf, 53296, 0x00000002 }, /* ADD */
{ op_d038_0_comp_nf, 53304, 0x00000002 }, /* ADD */
{ op_d039_0_comp_nf, 53305, 0x00000002 }, /* ADD */
{ op_d03a_0_comp_nf, 53306, 0x00000002 }, /* ADD */
{ op_d03b_0_comp_nf, 53307, 0x00000002 }, /* ADD */
{ op_d03c_0_comp_nf, 53308, 0x00000002 }, /* ADD */
{ op_d040_0_comp_nf, 53312, 0x00000000 }, /* ADD */
{ op_d048_0_comp_nf, 53320, 0x00000000 }, /* ADD */
{ op_d050_0_comp_nf, 53328, 0x00000000 }, /* ADD */
{ op_d058_0_comp_nf, 53336, 0x00000000 }, /* ADD */
{ op_d060_0_comp_nf, 53344, 0x00000000 }, /* ADD */
{ op_d068_0_comp_nf, 53352, 0x00000002 }, /* ADD */
{ op_d070_0_comp_nf, 53360, 0x00000002 }, /* ADD */
{ op_d078_0_comp_nf, 53368, 0x00000002 }, /* ADD */
{ op_d079_0_comp_nf, 53369, 0x00000002 }, /* ADD */
{ op_d07a_0_comp_nf, 53370, 0x00000002 }, /* ADD */
{ op_d07b_0_comp_nf, 53371, 0x00000002 }, /* ADD */
{ op_d07c_0_comp_nf, 53372, 0x00000002 }, /* ADD */
{ op_d080_0_comp_nf, 53376, 0x00000000 }, /* ADD */
{ op_d088_0_comp_nf, 53384, 0x00000000 }, /* ADD */
{ op_d090_0_comp_nf, 53392, 0x00000000 }, /* ADD */
{ op_d098_0_comp_nf, 53400, 0x00000000 }, /* ADD */
{ op_d0a0_0_comp_nf, 53408, 0x00000000 }, /* ADD */
{ op_d0a8_0_comp_nf, 53416, 0x00000002 }, /* ADD */
{ op_d0b0_0_comp_nf, 53424, 0x00000002 }, /* ADD */
{ op_d0b8_0_comp_nf, 53432, 0x00000002 }, /* ADD */
{ op_d0b9_0_comp_nf, 53433, 0x00000002 }, /* ADD */
{ op_d0ba_0_comp_nf, 53434, 0x00000002 }, /* ADD */
{ op_d0bb_0_comp_nf, 53435, 0x00000002 }, /* ADD */
{ op_d0bc_0_comp_nf, 53436, 0x00000002 }, /* ADD */
{ op_d0c0_0_comp_nf, 53440, 0x00000000 }, /* ADDA */
{ op_d0c8_0_comp_nf, 53448, 0x00000000 }, /* ADDA */
{ op_d0d0_0_comp_nf, 53456, 0x00000000 }, /* ADDA */
{ op_d0d8_0_comp_nf, 53464, 0x00000000 }, /* ADDA */
{ op_d0e0_0_comp_nf, 53472, 0x00000000 }, /* ADDA */
{ op_d0e8_0_comp_nf, 53480, 0x00000002 }, /* ADDA */
{ op_d0f0_0_comp_nf, 53488, 0x00000002 }, /* ADDA */
{ op_d0f8_0_comp_nf, 53496, 0x00000002 }, /* ADDA */
{ op_d0f9_0_comp_nf, 53497, 0x00000002 }, /* ADDA */
{ op_d0fa_0_comp_nf, 53498, 0x00000002 }, /* ADDA */
{ op_d0fb_0_comp_nf, 53499, 0x00000002 }, /* ADDA */
{ op_d0fc_0_comp_nf, 53500, 0x00000002 }, /* ADDA */
{ op_d100_0_comp_nf, 53504, 0x00000008 }, /* ADDX */
{ op_d108_0_comp_nf, 53512, 0x00000008 }, /* ADDX */
{ op_d110_0_comp_nf, 53520, 0x00000000 }, /* ADD */
{ op_d118_0_comp_nf, 53528, 0x00000000 }, /* ADD */
{ op_d120_0_comp_nf, 53536, 0x00000000 }, /* ADD */
{ op_d128_0_comp_nf, 53544, 0x00000002 }, /* ADD */
{ op_d130_0_comp_nf, 53552, 0x00000002 }, /* ADD */
{ op_d138_0_comp_nf, 53560, 0x00000002 }, /* ADD */
{ op_d139_0_comp_nf, 53561, 0x00000002 }, /* ADD */
{ op_d140_0_comp_nf, 53568, 0x00000008 }, /* ADDX */
{ op_d148_0_comp_nf, 53576, 0x00000008 }, /* ADDX */
{ op_d150_0_comp_nf, 53584, 0x00000000 }, /* ADD */
{ op_d158_0_comp_nf, 53592, 0x00000000 }, /* ADD */
{ op_d160_0_comp_nf, 53600, 0x00000000 }, /* ADD */
{ op_d168_0_comp_nf, 53608, 0x00000002 }, /* ADD */
{ op_d170_0_comp_nf, 53616, 0x00000002 }, /* ADD */
{ op_d178_0_comp_nf, 53624, 0x00000002 }, /* ADD */
{ op_d179_0_comp_nf, 53625, 0x00000002 }, /* ADD */
{ op_d180_0_comp_nf, 53632, 0x00000008 }, /* ADDX */
{ op_d188_0_comp_nf, 53640, 0x00000008 }, /* ADDX */
{ op_d190_0_comp_nf, 53648, 0x00000000 }, /* ADD */
{ op_d198_0_comp_nf, 53656, 0x00000000 }, /* ADD */
{ op_d1a0_0_comp_nf, 53664, 0x00000000 }, /* ADD */
{ op_d1a8_0_comp_nf, 53672, 0x00000002 }, /* ADD */
{ op_d1b0_0_comp_nf, 53680, 0x00000002 }, /* ADD */
{ op_d1b8_0_comp_nf, 53688, 0x00000002 }, /* ADD */
{ op_d1b9_0_comp_nf, 53689, 0x00000002 }, /* ADD */
{ op_d1c0_0_comp_nf, 53696, 0x00000000 }, /* ADDA */
{ op_d1c8_0_comp_nf, 53704, 0x00000000 }, /* ADDA */
{ op_d1d0_0_comp_nf, 53712, 0x00000000 }, /* ADDA */
{ op_d1d8_0_comp_nf, 53720, 0x00000000 }, /* ADDA */
{ op_d1e0_0_comp_nf, 53728, 0x00000000 }, /* ADDA */
{ op_d1e8_0_comp_nf, 53736, 0x00000002 }, /* ADDA */
{ op_d1f0_0_comp_nf, 53744, 0x00000002 }, /* ADDA */
{ op_d1f8_0_comp_nf, 53752, 0x00000002 }, /* ADDA */
{ op_d1f9_0_comp_nf, 53753, 0x00000002 }, /* ADDA */
{ op_d1fa_0_comp_nf, 53754, 0x00000002 }, /* ADDA */
{ op_d1fb_0_comp_nf, 53755, 0x00000002 }, /* ADDA */
{ op_d1fc_0_comp_nf, 53756, 0x00000002 }, /* ADDA */
{ op_e000_0_comp_nf, 57344, 0x00000000 }, /* ASR */
{ op_e008_0_comp_nf, 57352, 0x00000000 }, /* LSR */
{ op_e010_0_comp_nf, 57360, 0x00000008 }, /* ROXR */
{ op_e018_0_comp_nf, 57368, 0x00000000 }, /* ROR */
{ op_e020_0_comp_nf, 57376, 0x00000000 }, /* ASR */
{ op_e028_0_comp_nf, 57384, 0x00000000 }, /* LSR */
{ op_e030_0_comp_nf, 57392, 0x00000008 }, /* ROXR */
{ op_e038_0_comp_nf, 57400, 0x00000000 }, /* ROR */
{ op_e040_0_comp_nf, 57408, 0x00000000 }, /* ASR */
{ op_e048_0_comp_nf, 57416, 0x00000000 }, /* LSR */
{ op_e050_0_comp_nf, 57424, 0x00000008 }, /* ROXR */
{ op_e058_0_comp_nf, 57432, 0x00000000 }, /* ROR */
{ op_e060_0_comp_nf, 57440, 0x00000000 }, /* ASR */
{ op_e068_0_comp_nf, 57448, 0x00000000 }, /* LSR */
{ op_e070_0_comp_nf, 57456, 0x00000008 }, /* ROXR */
{ op_e078_0_comp_nf, 57464, 0x00000000 }, /* ROR */
{ op_e080_0_comp_nf, 57472, 0x00000000 }, /* ASR */
{ op_e088_0_comp_nf, 57480, 0x00000000 }, /* LSR */
{ op_e090_0_comp_nf, 57488, 0x00000008 }, /* ROXR */
{ op_e098_0_comp_nf, 57496, 0x00000000 }, /* ROR */
{ op_e0a0_0_comp_nf, 57504, 0x00000000 }, /* ASR */
{ op_e0a8_0_comp_nf, 57512, 0x00000000 }, /* LSR */
{ op_e0b0_0_comp_nf, 57520, 0x00000008 }, /* ROXR */
{ op_e0b8_0_comp_nf, 57528, 0x00000000 }, /* ROR */
{ op_e0d0_0_comp_nf, 57552, 0x00000000 }, /* ASRW */
{ op_e0d8_0_comp_nf, 57560, 0x00000000 }, /* ASRW */
{ op_e0e0_0_comp_nf, 57568, 0x00000000 }, /* ASRW */
{ op_e0e8_0_comp_nf, 57576, 0x00000002 }, /* ASRW */
{ op_e0f0_0_comp_nf, 57584, 0x00000002 }, /* ASRW */
{ op_e0f8_0_comp_nf, 57592, 0x00000002 }, /* ASRW */
{ op_e0f9_0_comp_nf, 57593, 0x00000002 }, /* ASRW */
{ op_e100_0_comp_nf, 57600, 0x00000000 }, /* ASL */
{ op_e108_0_comp_nf, 57608, 0x00000000 }, /* LSL */
{ op_e110_0_comp_nf, 57616, 0x00000008 }, /* ROXL */
{ op_e118_0_comp_nf, 57624, 0x00000000 }, /* ROL */
{ op_e120_0_comp_nf, 57632, 0x00000000 }, /* ASL */
{ op_e128_0_comp_nf, 57640, 0x00000000 }, /* LSL */
{ op_e130_0_comp_nf, 57648, 0x00000008 }, /* ROXL */
{ op_e138_0_comp_nf, 57656, 0x00000000 }, /* ROL */
{ op_e140_0_comp_nf, 57664, 0x00000000 }, /* ASL */
{ op_e148_0_comp_nf, 57672, 0x00000000 }, /* LSL */
{ op_e150_0_comp_nf, 57680, 0x00000008 }, /* ROXL */
{ op_e158_0_comp_nf, 57688, 0x00000000 }, /* ROL */
{ op_e160_0_comp_nf, 57696, 0x00000000 }, /* ASL */
{ op_e168_0_comp_nf, 57704, 0x00000000 }, /* LSL */
{ op_e170_0_comp_nf, 57712, 0x00000008 }, /* ROXL */
{ op_e178_0_comp_nf, 57720, 0x00000000 }, /* ROL */
{ op_e180_0_comp_nf, 57728, 0x00000000 }, /* ASL */
{ op_e188_0_comp_nf, 57736, 0x00000000 }, /* LSL */
{ op_e190_0_comp_nf, 57744, 0x00000008 }, /* ROXL */
{ op_e198_0_comp_nf, 57752, 0x00000000 }, /* ROL */
{ op_e1a0_0_comp_nf, 57760, 0x00000000 }, /* ASL */
{ op_e1a8_0_comp_nf, 57768, 0x00000000 }, /* LSL */
{ op_e1b0_0_comp_nf, 57776, 0x00000008 }, /* ROXL */
{ op_e1b8_0_comp_nf, 57784, 0x00000000 }, /* ROL */
{ op_e1d0_0_comp_nf, 57808, 0x00000000 }, /* ASLW */
{ op_e1d8_0_comp_nf, 57816, 0x00000000 }, /* ASLW */
{ op_e1e0_0_comp_nf, 57824, 0x00000000 }, /* ASLW */
{ op_e1e8_0_comp_nf, 57832, 0x00000002 }, /* ASLW */
{ op_e1f0_0_comp_nf, 57840, 0x00000002 }, /* ASLW */
{ op_e1f8_0_comp_nf, 57848, 0x00000002 }, /* ASLW */
{ op_e1f9_0_comp_nf, 57849, 0x00000002 }, /* ASLW */
{ op_e2d0_0_comp_nf, 58064, 0x00000000 }, /* LSRW */
{ op_e2d8_0_comp_nf, 58072, 0x00000000 }, /* LSRW */
{ op_e2e0_0_comp_nf, 58080, 0x00000000 }, /* LSRW */
{ op_e2e8_0_comp_nf, 58088, 0x00000002 }, /* LSRW */
{ op_e2f0_0_comp_nf, 58096, 0x00000002 }, /* LSRW */
{ op_e2f8_0_comp_nf, 58104, 0x00000002 }, /* LSRW */
{ op_e2f9_0_comp_nf, 58105, 0x00000002 }, /* LSRW */
{ op_e3d0_0_comp_nf, 58320, 0x00000000 }, /* LSLW */
{ op_e3d8_0_comp_nf, 58328, 0x00000000 }, /* LSLW */
{ op_e3e0_0_comp_nf, 58336, 0x00000000 }, /* LSLW */
{ op_e3e8_0_comp_nf, 58344, 0x00000002 }, /* LSLW */
{ op_e3f0_0_comp_nf, 58352, 0x00000002 }, /* LSLW */
{ op_e3f8_0_comp_nf, 58360, 0x00000002 }, /* LSLW */
{ op_e3f9_0_comp_nf, 58361, 0x00000002 }, /* LSLW */
#ifdef CPU_AARCH64
{ op_e4d0_0_comp_nf, 58576, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58576, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4d8_0_comp_nf, 58584, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58584, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4e0_0_comp_nf, 58592, 0x00000008 }, /* ROXRW */
#else
{ NULL, 58592, 0x00000008 }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4e8_0_comp_nf, 58600, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58600, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f0_0_comp_nf, 58608, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58608, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f8_0_comp_nf, 58616, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58616, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e4f9_0_comp_nf, 58617, 0x0000000a }, /* ROXRW */
#else
{ NULL, 58617, 0x0000000a }, /* ROXRW */
#endif
#ifdef CPU_AARCH64
{ op_e5d0_0_comp_nf, 58832, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58832, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5d8_0_comp_nf, 58840, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58840, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5e0_0_comp_nf, 58848, 0x00000008 }, /* ROXLW */
#else
{ NULL, 58848, 0x00000008 }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5e8_0_comp_nf, 58856, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58856, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f0_0_comp_nf, 58864, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58864, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f8_0_comp_nf, 58872, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58872, 0x0000000a }, /* ROXLW */
#endif
#ifdef CPU_AARCH64
{ op_e5f9_0_comp_nf, 58873, 0x0000000a }, /* ROXLW */
#else
{ NULL, 58873, 0x0000000a }, /* ROXLW */
#endif
{ op_e6d0_0_comp_nf, 59088, 0x00000000 }, /* RORW */
{ op_e6d8_0_comp_nf, 59096, 0x00000000 }, /* RORW */
{ op_e6e0_0_comp_nf, 59104, 0x00000000 }, /* RORW */
{ op_e6e8_0_comp_nf, 59112, 0x00000002 }, /* RORW */
{ op_e6f0_0_comp_nf, 59120, 0x00000002 }, /* RORW */
{ op_e6f8_0_comp_nf, 59128, 0x00000002 }, /* RORW */
{ op_e6f9_0_comp_nf, 59129, 0x00000002 }, /* RORW */
{ op_e7d0_0_comp_nf, 59344, 0x00000000 }, /* ROLW */
{ op_e7d8_0_comp_nf, 59352, 0x00000000 }, /* ROLW */
{ op_e7e0_0_comp_nf, 59360, 0x00000000 }, /* ROLW */
{ op_e7e8_0_comp_nf, 59368, 0x00000002 }, /* ROLW */
{ op_e7f0_0_comp_nf, 59376, 0x00000002 }, /* ROLW */
{ op_e7f8_0_comp_nf, 59384, 0x00000002 }, /* ROLW */
{ op_e7f9_0_comp_nf, 59385, 0x00000002 }, /* ROLW */
#ifdef CPU_AARCH64
{ op_e8c0_0_comp_nf, 59584, 0x00000002 }, /* BFTST */
#else
{ NULL, 59584, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8d0_0_comp_nf, 59600, 0x00000002 }, /* BFTST */
#else
{ NULL, 59600, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8e8_0_comp_nf, 59624, 0x00000002 }, /* BFTST */
#else
{ NULL, 59624, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f0_0_comp_nf, 59632, 0x00000002 }, /* BFTST */
#else
{ NULL, 59632, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f8_0_comp_nf, 59640, 0x00000002 }, /* BFTST */
#else
{ NULL, 59640, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8f9_0_comp_nf, 59641, 0x00000002 }, /* BFTST */
#else
{ NULL, 59641, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8fa_0_comp_nf, 59642, 0x00000002 }, /* BFTST */
#else
{ NULL, 59642, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e8fb_0_comp_nf, 59643, 0x00000002 }, /* BFTST */
#else
{ NULL, 59643, 0x00000000 }, /* BFTST */
#endif
#ifdef CPU_AARCH64
{ op_e9c0_0_comp_nf, 59840, 0x00000002 }, /* BFEXTU */
{ op_e9d0_0_comp_nf, 59856, 0x00000002 }, /* BFEXTU */
{ op_e9e8_0_comp_nf, 59880, 0x00000002 }, /* BFEXTU */
{ op_e9f0_0_comp_nf, 59888, 0x00000002 }, /* BFEXTU */
{ op_e9f8_0_comp_nf, 59896, 0x00000002 }, /* BFEXTU */
{ op_e9f9_0_comp_nf, 59897, 0x00000002 }, /* BFEXTU */
{ op_e9fa_0_comp_nf, 59898, 0x00000002 }, /* BFEXTU */
{ op_e9fb_0_comp_nf, 59899, 0x00000002 }, /* BFEXTU */
#else
{ NULL, 59840, 0x00000000 }, /* BFEXTU */
{ NULL, 59856, 0x00000000 }, /* BFEXTU */
{ NULL, 59880, 0x00000000 }, /* BFEXTU */
{ NULL, 59888, 0x00000000 }, /* BFEXTU */
{ NULL, 59896, 0x00000000 }, /* BFEXTU */
{ NULL, 59897, 0x00000000 }, /* BFEXTU */
{ NULL, 59898, 0x00000000 }, /* BFEXTU */
{ NULL, 59899, 0x00000000 }, /* BFEXTU */
#endif
#ifdef CPU_AARCH64
{ op_eac0_0_comp_nf, 60096, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60096, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_ead0_0_comp_nf, 60112, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60112, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eae8_0_comp_nf, 60136, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60136, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf0_0_comp_nf, 60144, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60144, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf8_0_comp_nf, 60152, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60152, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_eaf9_0_comp_nf, 60153, 0x00000002 }, /* BFCHG */
#else
{ NULL, 60153, 0x00000000 }, /* BFCHG */
#endif
#ifdef CPU_AARCH64
{ op_ebc0_0_comp_nf, 60352, 0x00000002 }, /* BFEXTS */
{ op_ebd0_0_comp_nf, 60368, 0x00000002 }, /* BFEXTS */
{ op_ebe8_0_comp_nf, 60392, 0x00000002 }, /* BFEXTS */
{ op_ebf0_0_comp_nf, 60400, 0x00000002 }, /* BFEXTS */
{ op_ebf8_0_comp_nf, 60408, 0x00000002 }, /* BFEXTS */
{ op_ebf9_0_comp_nf, 60409, 0x00000002 }, /* BFEXTS */
{ op_ebfa_0_comp_nf, 60410, 0x00000002 }, /* BFEXTS */
{ op_ebfb_0_comp_nf, 60411, 0x00000002 }, /* BFEXTS */
#else
{ NULL, 60352, 0x00000000 }, /* BFEXTS */
{ NULL, 60368, 0x00000000 }, /* BFEXTS */
{ NULL, 60392, 0x00000000 }, /* BFEXTS */
{ NULL, 60400, 0x00000000 }, /* BFEXTS */
{ NULL, 60408, 0x00000000 }, /* BFEXTS */
{ NULL, 60409, 0x00000000 }, /* BFEXTS */
{ NULL, 60410, 0x00000000 }, /* BFEXTS */
{ NULL, 60411, 0x00000000 }, /* BFEXTS */
#endif
#ifdef CPU_AARCH64
{ op_ecc0_0_comp_nf, 60608, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60608, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecd0_0_comp_nf, 60624, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60624, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ece8_0_comp_nf, 60648, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60648, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf0_0_comp_nf, 60656, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60656, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf8_0_comp_nf, 60664, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60664, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_ecf9_0_comp_nf, 60665, 0x00000002 }, /* BFCLR */
#else
{ NULL, 60665, 0x00000000 }, /* BFCLR */
#endif
#ifdef CPU_AARCH64
{ op_edc0_0_comp_nf, 60864, 0x00000002 }, /* BFFFO */
{ op_edd0_0_comp_nf, 60880, 0x00000002 }, /* BFFFO */
{ op_ede8_0_comp_nf, 60904, 0x00000002 }, /* BFFFO */
{ op_edf0_0_comp_nf, 60912, 0x00000002 }, /* BFFFO */
{ op_edf8_0_comp_nf, 60920, 0x00000002 }, /* BFFFO */
{ op_edf9_0_comp_nf, 60921, 0x00000002 }, /* BFFFO */
{ op_edfa_0_comp_nf, 60922, 0x00000002 }, /* BFFFO */
{ op_edfb_0_comp_nf, 60923, 0x00000002 }, /* BFFFO */
#else
{ NULL, 60864, 0x00000000 }, /* BFFFO */
{ NULL, 60880, 0x00000000 }, /* BFFFO */
{ NULL, 60904, 0x00000000 }, /* BFFFO */
{ NULL, 60912, 0x00000000 }, /* BFFFO */
{ NULL, 60920, 0x00000000 }, /* BFFFO */
{ NULL, 60921, 0x00000000 }, /* BFFFO */
{ NULL, 60922, 0x00000000 }, /* BFFFO */
{ NULL, 60923, 0x00000000 }, /* BFFFO */
#endif
#ifdef CPU_AARCH64
{ op_eec0_0_comp_nf, 61120, 0x00000002 }, /* BFSET */
#else
{ NULL, 61120, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eed0_0_comp_nf, 61136, 0x00000002 }, /* BFSET */
#else
{ NULL, 61136, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eee8_0_comp_nf, 61160, 0x00000002 }, /* BFSET */
#else
{ NULL, 61160, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef0_0_comp_nf, 61168, 0x00000002 }, /* BFSET */
#else
{ NULL, 61168, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef8_0_comp_nf, 61176, 0x00000002 }, /* BFSET */
#else
{ NULL, 61176, 0x00000000 }, /* BFSET */
#endif
#ifdef CPU_AARCH64
{ op_eef9_0_comp_nf, 61177, 0x00000002 }, /* BFSET */
#else
{ NULL, 61177, 0x00000000 }, /* BFSET */
#endif
{ op_efc0_0_comp_nf, 61376, 0x00000002 }, /* BFINS */
{ op_efd0_0_comp_nf, 61392, 0x00000002 }, /* BFINS */
{ op_efe8_0_comp_nf, 61416, 0x00000002 }, /* BFINS */
{ op_eff0_0_comp_nf, 61424, 0x00000002 }, /* BFINS */
{ op_eff8_0_comp_nf, 61432, 0x00000002 }, /* BFINS */
{ op_eff9_0_comp_nf, 61433, 0x00000002 }, /* BFINS */
{ NULL, 61440, 0x00000001 }, /* MMUOP030 */
{ NULL, 61448, 0x00000001 }, /* MMUOP030 */
{ NULL, 61456, 0x00000001 }, /* MMUOP030 */
{ NULL, 61464, 0x00000001 }, /* MMUOP030 */
{ NULL, 61472, 0x00000001 }, /* MMUOP030 */
{ NULL, 61480, 0x00000001 }, /* MMUOP030 */
{ NULL, 61488, 0x00000001 }, /* MMUOP030 */
{ NULL, 61496, 0x00000001 }, /* MMUOP030 */
{ NULL, 61497, 0x00000001 }, /* MMUOP030 */
{ op_f200_0_comp_nf, 61952, 0x00000022 }, /* FPP */
{ op_f208_0_comp_nf, 61960, 0x00000022 }, /* FPP */
{ op_f210_0_comp_nf, 61968, 0x00000022 }, /* FPP */
{ op_f218_0_comp_nf, 61976, 0x00000022 }, /* FPP */
{ op_f220_0_comp_nf, 61984, 0x00000022 }, /* FPP */
{ op_f228_0_comp_nf, 61992, 0x00000022 }, /* FPP */
{ op_f230_0_comp_nf, 62000, 0x00000022 }, /* FPP */
{ op_f238_0_comp_nf, 62008, 0x00000022 }, /* FPP */
{ op_f239_0_comp_nf, 62009, 0x00000022 }, /* FPP */
{ op_f23a_0_comp_nf, 62010, 0x00000022 }, /* FPP */
{ op_f23b_0_comp_nf, 62011, 0x00000022 }, /* FPP */
{ op_f23c_0_comp_nf, 62012, 0x00000022 }, /* FPP */
{ op_f240_0_comp_nf, 62016, 0x00000006 }, /* FScc */
{ NULL, 62024, 0x00000021 }, /* FDBcc */
{ op_f250_0_comp_nf, 62032, 0x00000006 }, /* FScc */
{ op_f258_0_comp_nf, 62040, 0x00000006 }, /* FScc */
{ op_f260_0_comp_nf, 62048, 0x00000006 }, /* FScc */
{ op_f268_0_comp_nf, 62056, 0x00000006 }, /* FScc */
{ op_f270_0_comp_nf, 62064, 0x00000006 }, /* FScc */
{ op_f278_0_comp_nf, 62072, 0x00000006 }, /* FScc */
{ op_f279_0_comp_nf, 62073, 0x00000006 }, /* FScc */
{ NULL, 62074, 0x00000021 }, /* FTRAPcc */
{ NULL, 62075, 0x00000021 }, /* FTRAPcc */
{ NULL, 62076, 0x00000021 }, /* FTRAPcc */
{ op_f280_0_comp_nf, 62080, 0x00000005 }, /* FBcc */
{ op_f2c0_0_comp_nf, 62144, 0x00000005 }, /* FBcc */
{ NULL, 62224, 0x00000020 }, /* FSAVE */
{ NULL, 62240, 0x00000020 }, /* FSAVE */
{ NULL, 62248, 0x00000020 }, /* FSAVE */
{ NULL, 62256, 0x00000020 }, /* FSAVE */
{ NULL, 62264, 0x00000020 }, /* FSAVE */
{ NULL, 62265, 0x00000020 }, /* FSAVE */
{ NULL, 62288, 0x00000020 }, /* FRESTORE */
{ NULL, 62296, 0x00000020 }, /* FRESTORE */
{ NULL, 62312, 0x00000020 }, /* FRESTORE */
{ NULL, 62320, 0x00000020 }, /* FRESTORE */
{ NULL, 62328, 0x00000020 }, /* FRESTORE */
{ NULL, 62329, 0x00000020 }, /* FRESTORE */
{ NULL, 62330, 0x00000020 }, /* FRESTORE */
{ NULL, 62331, 0x00000020 }, /* FRESTORE */
{ NULL, 62472, 0x00000001 }, /* CINVL */
{ NULL, 62480, 0x00000001 }, /* CINVP */
{ NULL, 62488, 0x00000001 }, /* CINVA */
{ NULL, 62489, 0x00000001 }, /* CINVA */
{ NULL, 62490, 0x00000001 }, /* CINVA */
{ NULL, 62491, 0x00000001 }, /* CINVA */
{ NULL, 62492, 0x00000001 }, /* CINVA */
{ NULL, 62493, 0x00000001 }, /* CINVA */
{ NULL, 62494, 0x00000001 }, /* CINVA */
{ NULL, 62495, 0x00000001 }, /* CINVA */
{ NULL, 62504, 0x00000001 }, /* CPUSHL */
{ NULL, 62512, 0x00000001 }, /* CPUSHP */
{ NULL, 62520, 0x00000001 }, /* CPUSHA */
{ NULL, 62521, 0x00000001 }, /* CPUSHA */
{ NULL, 62522, 0x00000001 }, /* CPUSHA */
{ NULL, 62523, 0x00000001 }, /* CPUSHA */
{ NULL, 62524, 0x00000001 }, /* CPUSHA */
{ NULL, 62525, 0x00000001 }, /* CPUSHA */
{ NULL, 62526, 0x00000001 }, /* CPUSHA */
{ NULL, 62527, 0x00000001 }, /* CPUSHA */
{ NULL, 62720, 0x00000001 }, /* PFLUSHN */
{ NULL, 62728, 0x00000001 }, /* PFLUSH */
{ NULL, 62736, 0x00000001 }, /* PFLUSHAN */
{ NULL, 62744, 0x00000001 }, /* PFLUSHA */
{ NULL, 62792, 0x00000001 }, /* PTESTW */
{ NULL, 62824, 0x00000001 }, /* PTESTR */
{ op_f600_0_comp_nf, 62976, 0x00000002 }, /* MOVE16 */
{ op_f608_0_comp_nf, 62984, 0x00000002 }, /* MOVE16 */
{ op_f610_0_comp_nf, 62992, 0x00000002 }, /* MOVE16 */
{ op_f618_0_comp_nf, 63000, 0x00000002 }, /* MOVE16 */
{ op_f620_0_comp_nf, 63008, 0x00000002 }, /* MOVE16 */
{ 0, 65536, 0 }};
#endif
