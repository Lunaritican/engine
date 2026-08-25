/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#if defined(_MSC_VER) && (_MSC_VER < 1800)
#include <stdint.h>
#define PRId8 "d"
#define PRId16 "d"
#define PRId32 "I32d"
#define PRId64 "I64d"
#define PRIdPTR "Id"
#define PRIi8 "i"
#define PRIi16 "i"
#define PRIi32 "I32i"
#define PRIi64 "I64i"
#define PRIiPTR "Ii"
#define PRIu8 "u"
#define PRIu16 "u"
#define PRIu32 "I32u"
#define PRIu64 "I64u"
#define PRIuPTR "Iu"
#define PRIo8 "o"
#define PRIo16 "o"
#define PRIo32 "I32o"
#define PRIo64 "I64o"
#define PRIoPTR "Io"
#define PRIx8 "x"
#define PRIx16 "x"
#define PRIx32 "I32x"
#define PRIx64 "I64x"
#define PRIxPTR "Ix"
#define PRIX8 "X"
#define PRIX16 "X"
#define PRIX32 "I32X"
#define PRIX64 "I64X"
#define PRIXPTR "IX"
#define PRIdLEAST8 PRId8
#define PRIdLEAST16 PRId16
#define PRIdLEAST32 PRId32
#define PRIdLEAST64 PRId64
#define PRIuLEAST8 PRIu8
#define PRIuLEAST16 PRIu16
#define PRIuLEAST32 PRIu32
#define PRIuLEAST64 PRIu64
#define PRIdFAST8 PRId8
#define PRIdFAST16 PRId16
#define PRIdFAST32 PRId32
#define PRIdFAST64 PRId64
#define PRIuFAST8 PRIu8
#define PRIuFAST16 PRIu16
#define PRIuFAST32 PRIu32
#define PRIuFAST64 PRIu64
#define PRIdMAX PRId64
#define PRIuMAX PRIu64
#define PRIxMAX PRIx64
#define PRIXMAX PRIX64
#define PRIoMAX PRIo64
#define SCNd8 "hhd"
#define SCNd16 "hd"
#define SCNd32 "I32d"
#define SCNd64 "I64d"
#define SCNdPTR "Id"
#define SCNu8 "hhu"
#define SCNu16 "hu"
#define SCNu32 "I32u"
#define SCNu64 "I64u"
#define SCNuPTR "Iu"
#define SCNx8 "hhx"
#define SCNx16 "hx"
#define SCNx32 "I32x"
#define SCNx64 "I64x"
#define SCNxPTR "Ix"
#else
#if defined(_MSC_VER)
#include <../include/inttypes.h>
#else
#include_next <inttypes.h>
#endif
#endif /* _MSC_VER < 1800 */