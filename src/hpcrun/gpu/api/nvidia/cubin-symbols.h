// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

//***************************************************************************
//
// File: cubin-symbols.h
//
// Purpose:
//   interface to determine cubin symbol relocation values that will be used
//   by hpcstruct
//
//***************************************************************************

#ifndef cubin_symbols_h
#define cubin_symbols_h



//******************************************************************************
// type definitions
//******************************************************************************

typedef struct Elf_SymbolVector {
  int nsymbols;
  unsigned long *symbols;
  // TENPROF: per-symbol function name (strdup'd; NULL for non-FUNC entries). Needed
  // to query each function's ABSOLUTE loaded pc via sanitizerGetFunctionPcAndSize at
  // module-load, so the pcs registered to redshow match the absolute record->pc that
  // the gpu-patch reports (otherwise transform_pc subtracts a cubin-relative base
  // from an absolute pc -> garbage offset -> broken CPU-side tensor<->pc attribution).
  char **names;
} Elf_SymbolVector;



//******************************************************************************
// interface functions
//******************************************************************************

Elf_SymbolVector *
computeCubinFunctionOffsets
(
 const char *cubin_ptr,
 size_t cubin_len
);



#endif
