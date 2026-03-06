// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

#ifndef __LINE_WRAPPING_H__
#define __LINE_WRAPPING_H__

#include <stddef.h>

size_t strwrap(char * s, size_t s_bufsize, int w, char *** line_ret, int ** len_ret);

#endif
