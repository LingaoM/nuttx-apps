/****************************************************************************
 * apps/testing/signest/signest_main.c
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

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum source_e
{
  SELF,
  TIMER_IRQ,
  SENDER,
  QUEUED
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile sig_atomic_t g_depth;
static volatile sig_atomic_t g_peak;
static volatile sig_atomic_t g_calls;
static volatile sig_atomic_t g_error;
static volatile sig_atomic_t g_done;
static volatile sig_atomic_t g_next;
static volatile sig_atomic_t g_limit;
static volatile sig_atomic_t g_mode;
static timer_t g_timer;
static sem_t g_go;
static pthread_t g_target;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int arm_timer(void)
{
  struct itimerspec ts;

  memset(&ts, 0, sizeof(ts));
  ts.it_value.tv_nsec = 3000000;
  return timer_settime(g_timer, 0, &ts, NULL);
}

static void wait_for(volatile sig_atomic_t *value, int goal)
{
  unsigned int count;

  /* No syscalls or yield points.  Bound the loop on a broken build. */

  for (count = 0; count < 50000000 && *value < goal; count++)
    {
    }

  if (*value < goal)
    {
      g_error = 1;
    }
}

static void handler(int signo)
{
  volatile unsigned int guard = 0x12340000 + g_depth;
  sigset_t mask;
  int depth;
  int call;

  depth = ++g_depth;
  call = ++g_calls;

  if (depth > g_peak)
    {
      g_peak = depth;
    }

  if (g_mode == QUEUED)
    {
      /* The sender queued both actions before the outer handler ran.
       * SIGUSR2 must stay queued while SIGUSR1 reenters.
       */

      if (signo != (call < 3 ? SIGUSR1 : SIGUSR2) ||
          depth != (call == 2 ? 2 : 1))
        {
          g_error = 8;
        }
    }
  else if (signo != (call == 1 ? SIGUSR1 : g_next) ||
           pthread_self() != g_target)
    {
      g_error = 2;
    }

  errno = ERANGE;
  if (call < g_limit && (g_mode != QUEUED || call == 1))
    {
      if (g_mode == TIMER_IRQ)
        {
          if (arm_timer() != 0)
            {
              g_error = 3;
            }

          wait_for(&g_calls, call + 1);
        }
      else if (g_mode == SENDER)
        {
          sem_post(&g_go);
          wait_for(&g_calls, call + 1);
        }
      else if (pthread_kill(g_target, g_next) != 0)
        {
          g_error = 4;
        }
    }

  if (depth != g_depth || guard != 0x12340000 + depth - 1 ||
      errno != ERANGE)
    {
      g_error = 5;
    }

  /* A change in the inner handler must not leak into the outer one. */

  if (g_mode == TIMER_IRQ)
    {
      sigprocmask(SIG_SETMASK, NULL, &mask);
      if (sigismember(&mask, SIGUSR2))
        {
          g_error = 9;
        }

      if (call == g_limit)
        {
          sigemptyset(&mask);
          sigaddset(&mask, SIGUSR2);
          sigprocmask(SIG_BLOCK, &mask, NULL);
        }
    }

  errno = EDOM;
  g_depth--;
  g_done++;
}

static FAR void *sender(FAR void *arg)
{
  if (sem_wait(&g_go) != 0 ||
      (g_mode == QUEUED && pthread_kill(g_target, SIGUSR1) != 0) ||
      pthread_kill(g_target, SIGUSR2) != 0)
    {
      g_error = 6;
    }

  return NULL;
}

static int run_case(FAR const char *name, int flags, int block, int next,
                    enum source_e mode, int calls, int peak)
{
  struct sigaction act;
  sigset_t mask;
  pthread_t thread;
  pthread_attr_t attr;
  struct sched_param param;

  g_depth = 0;
  g_peak = 0;
  g_calls = 0;
  g_done = 0;
  g_error = 0;
  g_next = next;
  g_limit = calls;
  g_mode = mode;

  memset(&act, 0, sizeof(act));
  act.sa_handler = handler;
  act.sa_flags = flags;
  sigemptyset(&act.sa_mask);
  if (block != 0)
    {
      sigaddset(&act.sa_mask, block);
    }

  if (sigaction(SIGUSR1, &act, NULL) != 0 ||
      sigaction(SIGUSR2, &act, NULL) != 0)
    {
      return 1;
    }

  if (mode == SENDER || mode == QUEUED)
    {
      pthread_attr_init(&attr);
      pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
      sched_getparam(0, &param);
      param.sched_priority++;
      pthread_attr_setschedparam(&attr, &param);
      if (pthread_create(&thread, &attr, sender, NULL) != 0)
        {
          return 1;
        }

      pthread_attr_destroy(&attr);
    }

  errno = EBUSY;
  if (mode == TIMER_IRQ)
    {
      if (arm_timer() != 0)
        {
          return 1;
        }

      wait_for(&g_done, calls);
    }
  else if (mode == QUEUED)
    {
      sem_post(&g_go);
    }
  else if (pthread_kill(g_target, SIGUSR1) != 0)
    {
      return 1;
    }

  if (errno != EBUSY)
    {
      g_error = 7;
    }

  if (mode == SENDER || mode == QUEUED)
    {
      pthread_join(thread, NULL);
    }

  sigprocmask(SIG_SETMASK, NULL, &mask);
  if (g_error != 0 || g_calls != calls || g_done != calls ||
      g_peak != peak || g_depth != 0 || sigismember(&mask, SIGUSR1) ||
      sigismember(&mask, SIGUSR2))
    {
      printf("%s: calls=%d done=%d peak=%d expected=%d error=%d\n",
             name, (int)g_calls, (int)g_done, (int)g_peak, peak,
             (int)g_error);
      sigemptyset(&mask);
      sigaddset(&mask, SIGUSR1);
      sigaddset(&mask, SIGUSR2);
      sigprocmask(SIG_UNBLOCK, &mask, NULL);
      return 1;
    }

  printf("%s: calls=%d depth=%d\n", name, calls, peak);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct sigevent event;
  struct sigaction old1;
  struct sigaction old2;
  sigset_t oldmask;
  sigset_t set;
  int errors = 0;

  g_target = pthread_self();
  memset(&event, 0, sizeof(event));
  event.sigev_notify = SIGEV_SIGNAL | SIGEV_THREAD_ID;
  event.sigev_notify_thread_id = gettid();
  event.sigev_signo = SIGUSR1;
  if (timer_create(CLOCK_MONOTONIC, &event, &g_timer) != 0)
    {
      return 1;
    }

  sem_init(&g_go, 0, 0);
  sigaction(SIGUSR1, NULL, &old1);
  sigaction(SIGUSR2, NULL, &old2);
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  sigaddset(&set, SIGUSR2);
  sigprocmask(SIG_UNBLOCK, &set, &oldmask);

  errors += run_case("default", 0, 0, SIGUSR1, SELF, 2, 1);
  errors += run_case("different", 0, 0, SIGUSR2, SELF, 2, 2);
  errors += run_case("masked", 0, SIGUSR2, SIGUSR2, SELF, 2, 1);
  errors += run_case("nodefer", SA_NODEFER, 0, SIGUSR1, SELF, 3, 3);
  errors += run_case("explicit", SA_NODEFER, SIGUSR1, SIGUSR1, SELF, 2, 1);
  errors += run_case("timer", SA_NODEFER, 0, SIGUSR1, TIMER_IRQ, 3, 3);
  errors += run_case("sender", 0, 0, SIGUSR2, SENDER, 2, 2);
  errors += run_case("queued", SA_NODEFER, SIGUSR2, SIGUSR1, QUEUED, 3, 2);

  timer_delete(g_timer);
  sem_destroy(&g_go);
  sigaction(SIGUSR1, &old1, NULL);
  sigaction(SIGUSR2, &old2, NULL);
  sigprocmask(SIG_SETMASK, &oldmask, NULL);
  printf("signest: %d failures, %s\n", errors,
         errors != 0 ? "FAIL" : "PASS");
  return errors != 0;
}
