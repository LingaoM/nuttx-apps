/****************************************************************************
 * apps/testing/ostest/libc_ucontext.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <assert.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if defined(CONFIG_ARCH_SIM) && defined(CONFIG_SIM_WALLTIME_SIGNAL)
/* A host SIGALRM handler runs on the active stack in SIM. */

#  define UCONTEXT_STACK_SIZE 65536
#else
#  define UCONTEXT_STACK_SIZE 4096
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static ucontext_t g_caller;
static ucontext_t g_worker;
static volatile int g_step;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int ucontext_signal_blocked(void)
{
  sigset_t current;

  VERIFY(sigprocmask(SIG_SETMASK, NULL, &current));
  return sigismember(&current, SIGUSR1);
}

static void ucontext_worker(int a, int b, int c, int d, int e,
                            int f, int g, int h, int i, int j)
{
  uintptr_t base = (uintptr_t)g_worker.uc_stack.ss_sp;
  uintptr_t local = (uintptr_t)&base;

  ASSERT(local >= base && local - base < UCONTEXT_STACK_SIZE);
  ASSERT(a == -1 && b == 2 && c == 3 && d == 4 && e == 5);
  ASSERT(f == 6 && g == -7 && h == 8 && i == -9 && j == 10);
  ASSERT(ucontext_signal_blocked() == 1);
  g_step = 1;

  VERIFY(swapcontext(&g_worker, &g_caller));
  ASSERT(ucontext_signal_blocked() == 1);
  g_step = 2;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void ucontext_test(void)
{
  FAR void *stack;
  sigset_t original;
  sigset_t signal;
  volatile bool resumed = false;

  stack = malloc(UCONTEXT_STACK_SIZE);
  ASSERT(stack != NULL);

  sigemptyset(&signal);
  sigaddset(&signal, SIGUSR1);
  VERIFY(sigprocmask(SIG_UNBLOCK, &signal, &original));

  VERIFY(getcontext(&g_worker));
  sigaddset(&g_worker.uc_sigmask, SIGUSR1);
  g_worker.uc_stack.ss_sp = stack;
  g_worker.uc_stack.ss_size = UCONTEXT_STACK_SIZE;
  g_worker.uc_stack.ss_flags = 0;
  g_worker.uc_link = &g_caller;
  makecontext(&g_worker, (CODE void (*)(void))ucontext_worker, 10,
              -1, 2, 3, 4, 5, 6, -7, 8, -9, 10);

  /* The successor is selected when makecontext() runs. */

  g_worker.uc_link = NULL;
  g_step = 0;
  VERIFY(swapcontext(&g_caller, &g_worker));
  ASSERT(g_step == 1 && ucontext_signal_blocked() == 0);

  VERIFY(swapcontext(&g_caller, &g_worker));
  ASSERT(g_step == 2 && ucontext_signal_blocked() == 0);

  VERIFY(getcontext(&g_caller));
  if (!resumed)
    {
      resumed = true;
      VERIFY(sigprocmask(SIG_BLOCK, &signal, NULL));
      setcontext(&g_caller);
      PANIC();
    }

  ASSERT(ucontext_signal_blocked() == 0);
  VERIFY(sigprocmask(SIG_SETMASK, &original, NULL));
  free(stack);

  puts("ucontext_test: PASS");
}
