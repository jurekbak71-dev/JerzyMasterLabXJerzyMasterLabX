#ifndef MASTERLABPRO_DYNAMIC_EQ_H
#define MASTERLABPRO_DYNAMIC_EQ_H

#include "masterlabpro_module_abi.h"

#define MLP_DYNAMIC_EQ_TYPE_HI UINT64_C(0x4d4c504445514231)
#define MLP_DYNAMIC_EQ_TYPE_LO UINT64_C(0x8fb39b4513e2a605)
#define MLP_DYNAMIC_EQ_BAND_COUNT 8u
#define MLP_DYNAMIC_EQ_PARAMETERS_PER_BAND 8u
#define MLP_DYNAMIC_EQ_PARAMETER_COUNT 64u

typedef float (MLP_CALL *MlpReadDynamicEqV1)(const MlpInstance*, uint32_t);

#endif
