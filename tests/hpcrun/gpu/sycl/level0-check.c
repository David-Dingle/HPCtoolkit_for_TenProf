// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

#include <stdio.h>
#include <stdlib.h>
#include <ze_api.h>

int main(void) {
  ze_result_t rc = zeInit(ZE_INIT_FLAG_GPU_ONLY);
  if (rc != ZE_RESULT_SUCCESS) {
    fprintf(stderr, "level0-check: zeInit() failed – no Level Zero GPUs available\n");
    return 77;
  }
  return 0;
}
