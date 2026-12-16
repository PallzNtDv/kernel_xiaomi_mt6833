/* SPDX-License-Identifier: MIT */
/* Tracepoints desligados no backport: o TRACE_INCLUDE_PATH do upstream
 * aponta para a árvore do kernel, não para o módulo externo. */
#ifndef _PF_GPU_SCHED_TRACE_STUB_H_
#define _PF_GPU_SCHED_TRACE_STUB_H_
#define trace_drm_sched_job(...) do { } while (0)
#define trace_drm_run_job(...) do { } while (0)
#define trace_drm_sched_process_job(...) do { } while (0)
#define trace_drm_sched_job_wait_dep(...) do { } while (0)
#endif
