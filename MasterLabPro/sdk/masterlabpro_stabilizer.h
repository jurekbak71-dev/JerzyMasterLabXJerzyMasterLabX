#ifndef MASTERLABPRO_STABILIZER_H
#define MASTERLABPRO_STABILIZER_H

#include "masterlabpro_module_abi.h"

#define MLP_STABILIZER_TYPE_HI UINT64_C(0x4d4c505354423031)
#define MLP_STABILIZER_TYPE_LO UINT64_C(0x9f124ef8cce8a1d3)
#define MLP_STABILIZER_PARAMETER_COUNT 10u
#define MLP_STABILIZER_BAND_COUNT 12u

// b0, b1, b2, a1, a2 for each applied bell, followed by dry mix.
#define MLP_STABILIZER_RESPONSE_SIZE (5u * MLP_STABILIZER_BAND_COUNT + 1u)
typedef MlpResult (MLP_CALL *MlpReadStabilizerResponseV1)(const MlpInstance*, float*, uint32_t);

#endif
