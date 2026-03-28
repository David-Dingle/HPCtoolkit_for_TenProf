// SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
//
// SPDX-License-Identifier: Apache-2.0

// -*-Mode: C++;-*- // technically C99

#ifndef __PERF_EVENT_OPEN_H__
#define __PERF_EVENT_OPEN_H__

#include <unistd.h>             // pid_t
#include <linux/perf_event.h>   // perf data structure

int
perf_event_open(struct perf_event_attr *hw_event, pid_t pid,
         int cpu, int group_fd, unsigned long flags);

#endif
