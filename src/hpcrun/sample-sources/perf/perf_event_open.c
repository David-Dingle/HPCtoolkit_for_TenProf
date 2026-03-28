// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#define _GNU_SOURCE

#include <unistd.h>             // pid_t
#include <asm/unistd.h>         // __NR_perf_event_open
#include <linux/perf_event.h>   // perf data structure

//----------------------------------------------------------
// create a new event
//----------------------------------------------------------

int
perf_event_open(struct perf_event_attr *hw_event, pid_t pid,
         int cpu, int group_fd, unsigned long flags)
{
   int ret;

   ret = (int)syscall(__NR_perf_event_open, hw_event, pid, cpu, group_fd, flags);
   return ret;
}
