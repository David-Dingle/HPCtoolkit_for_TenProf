// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef __DEFSTRINGS_H__
#define __DEFSTRINGS_H__

//*****************************************************************************
// File: defstring.h
//
// Description:
//   Compile-time operations for constant strings defined by a #DEFINE.
//
// History:
//   2 March 2026 - Bradley Broom - created
//
//*****************************************************************************


// Determine at compile time the length of a constant string defined by #DEFINE.
// We subtract 1 because the terminating null is included in sizeof.
#define DEFSTRLEN(s)	(sizeof(s)-1)


#endif  // ! __DEFSTRINGS_H__
