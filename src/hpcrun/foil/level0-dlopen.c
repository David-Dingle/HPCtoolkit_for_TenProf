// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

//******************************************************************************
// hpctoolkit includes
//******************************************************************************

#include "common.h"
#include "level0-private.h"

//******************************************************************************
// macros
//******************************************************************************

#define FORALL_LEVEL0_FUNCTIONS(MACRO)                                                 \
  MACRO(zeInit)                                                                        \
  MACRO(zeDriverGet)                                                                   \
  MACRO(zeDriverGetExtensionFunctionAddress)                                           \
  MACRO(zeDeviceGet)                                                                   \
  MACRO(zeDeviceGetProperties)                                                         \
  MACRO(zeEventCreate)                                                                 \
  MACRO(zeEventDestroy)                                                                \
  MACRO(zeEventPoolCreate)                                                             \
  MACRO(zeEventPoolDestroy)                                                            \
  MACRO(zeEventQueryStatus)                                                            \
  MACRO(zeEventQueryKernelTimestamp)                                                   \
  MACRO(zeEventQueryKernelTimestampsExt)                                               \
  MACRO(zeMemGetAllocProperties)                                                       \
  MACRO(zeCommandListAppendLaunchKernel)                                               \
  MACRO(zeCommandListAppendMemoryCopy)                                                 \
  MACRO(zeCommandListCreate)                                                           \
  MACRO(zeCommandListCreateImmediate)                                                  \
  MACRO(zeCommandListDestroy)                                                          \
  MACRO(zeCommandListReset)                                                            \
  MACRO(zeCommandQueueExecuteCommandLists)                                             \
  MACRO(zeEventHostReset)                                                              \
  MACRO(zeModuleCreate)                                                                \
  MACRO(zeModuleDestroy)                                                               \
  MACRO(zeKernelCreate)                                                                \
  MACRO(zeKernelDestroy)                                                               \
  MACRO(zeFenceDestroy)                                                                \
  MACRO(zeFenceReset)                                                                  \
  MACRO(zeCommandQueueSynchronize)                                                     \
  MACRO(zeKernelGetName)                                                               \
  MACRO(zetModuleGetDebugInfo)                                                         \
  MACRO(zeDeviceGetGlobalTimestamps)                                                   \
  MACRO(zetMetricGroupGet)                                                             \
  MACRO(zetMetricGroupGetProperties)                                                   \
  MACRO(zeContextCreate)                                                               \
  MACRO(zeContextDestroy)                                                              \
  MACRO(zeDeviceGetSubDevices)                                                         \
  MACRO(zeDeviceGetRootDevice)                                                         \
  MACRO(zeDriverGetApiVersion)                                                         \
  MACRO(zeEventHostSynchronize)                                                        \
  MACRO(zeEventHostSignal)                                                             \
  MACRO(zeModuleGetKernelNames)                                                        \
  MACRO(zeModuleGetFunctionPointer)                                                    \
  MACRO(zeKernelGetProperties)                                                         \
  MACRO(zeCommandListGetDeviceHandle)                                                  \
  MACRO(zetMetricGet)                                                                  \
  MACRO(zetMetricGetProperties)                                                        \
  MACRO(zetContextActivateMetricGroups)                                                \
  MACRO(zetMetricStreamerOpen)                                                         \
  MACRO(zetMetricStreamerClose)                                                        \
  MACRO(zetMetricGroupGet)                                                             \
  MACRO(zetMetricStreamerReadData)                                                     \
  MACRO(zetMetricGroupCalculateMultipleMetricValuesExp)                                \
  MACRO(zelTracerSetPrologues)                                                         \
  MACRO(zelTracerSetEpilogues)                                                         \
  MACRO(zelTracerSetEnabled)                                                           \
  MACRO(zelTracerCreate)                                                               \
  MACRO(zelTracerDestroy)

//******************************************************************************
// public variables
//******************************************************************************

HPCRUN_EXPOSED_API const struct hpcrun_foil_appdispatch_level0 hpcrun_dispatch_level0 = {
#define INIT_FIELD(n) .n = &n,
    FORALL_LEVEL0_FUNCTIONS(INIT_FIELD)
#undef INIT_FIELD
};
