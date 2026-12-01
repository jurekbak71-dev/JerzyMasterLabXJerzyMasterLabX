#pragma once
#include "masterlabpro_module_abi.h"

#define MLP_FINAL_MAXIMIZER_TYPE_HI UINT64_C(0x4d4c504d4158494d)
#define MLP_FINAL_MAXIMIZER_TYPE_LO UINT64_C(0x679bc4e2f106d853)
#define MLP_FINAL_MAXIMIZER_PARAMETER_COUNT 10u

/* masterlabpro_read_dynamics_v1 fields hold two packed IEEE 754 float values. */
#define MLP_MAXIMIZER_PEAKS_FIELD 0u /* input, output estimated dBTP */
#define MLP_MAXIMIZER_REDUCTION_FIELD 1u /* limiter, density reduction dB */
