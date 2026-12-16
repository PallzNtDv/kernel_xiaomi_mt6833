/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Camada de compatibilidade: panfrost/drm_sched do Linux 5.4 sobre o
 * kernel 4.19 downstream da MediaTek (xiaomi-thunder). Incluida em toda
 * unidade de compilacao pelo Kbuild (-include).
 */
#ifndef _PF_COMPAT_H_
#define _PF_COMPAT_H_

#include <linux/version.h>
#include <linux/reservation.h>
#include <linux/idr.h>
#include <drm/drm.h>
#include <drm/drmP.h>
#include <drm/drm_gem.h>
#include <linux/dma-buf-map.h>
#include "pf/xarray_compat.h"

/* 5.8: helpers de sg_table. */
#include <linux/scatterlist.h>
#include <linux/dma-mapping.h>
#ifndef for_each_sgtable_sg
#define for_each_sgtable_sg(sgt, sg, i)		for_each_sg((sgt)->sgl, sg, (sgt)->orig_nents, i)
#define for_each_sgtable_dma_sg(sgt, sg, i)	for_each_sg((sgt)->sgl, sg, (sgt)->nents, i)
static inline int dma_map_sgtable(struct device *dev, struct sg_table *sgt,
				  enum dma_data_direction dir, unsigned long attrs)
{
	int nents = dma_map_sg_attrs(dev, sgt->sgl, sgt->orig_nents, dir, attrs);

	if (nents <= 0)
		return -EINVAL;
	sgt->nents = nents;
	return 0;
}
static inline void dma_unmap_sgtable(struct device *dev, struct sg_table *sgt,
				     enum dma_data_direction dir, unsigned long attrs)
{
	dma_unmap_sg_attrs(dev, sgt->sgl, sgt->orig_nents, dir, attrs);
}
#endif

/* mm/internal.h no 4.19. */
#include <linux/mm.h>
static inline bool is_cow_mapping(vm_flags_t flags)
{
	return (flags & (VM_SHARED | VM_MAYWRITE)) == VM_MAYWRITE;
}

/* 5.8: anotacoes de lockdep da sinalizacao de fences; aqui sem efeito. */
#include <linux/dma-fence.h>
static inline bool dma_fence_begin_signalling(void)
{
	return true;
}
static inline void dma_fence_end_signalling(bool cookie)
{
}

/* 6.x (retroportado no 5.15.y): instante em que a fence sinalizou. */
static inline ktime_t dma_fence_timestamp(struct dma_fence *fence)
{
	if (WARN_ON(!test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)))
		return ktime_get();

	while (!test_bit(DMA_FENCE_FLAG_TIMESTAMP_BIT, &fence->flags))
		cpu_relax();

	return fence->timestamp;
}

/* 5.9: prioridade FIFO minima para a thread do scheduler. */
#if !defined(sched_set_fifo_low)
#include <linux/sched.h>
#include <uapi/linux/sched/types.h>
static inline void sched_set_fifo_low(struct task_struct *p)
{
	struct sched_param sp = { .sched_priority = 1 };

	WARN_ON_ONCE(sched_setscheduler(p, SCHED_FIFO, &sp) != 0);
}
#endif

/* 5.x: drm_gem_object_put e o antigo _unlocked (o do 4.19 exige struct_mutex). */
#define drm_gem_object_put drm_gem_object_put_unlocked
/* 5.14: nomes sem _rcu. */
#define dma_resv_get_excl_unlocked	reservation_object_get_excl_rcu
#define dma_resv_wait_timeout		reservation_object_wait_timeout_rcu

/* dma_resv (5.4) era reservation_object (4.19). */
#define dma_resv			reservation_object
#define dma_resv_add_excl_fence		reservation_object_add_excl_fence
#define dma_resv_get_excl_rcu		reservation_object_get_excl_rcu
#define dma_resv_wait_timeout_rcu	reservation_object_wait_timeout_rcu

struct drm_gem_object;
struct drm_file;
struct ww_acquire_ctx;

/* Versao do 5.4, que tolera paginas nulas (BO heap). */
struct page;
#define drm_gem_put_pages pf_drm_gem_put_pages
void pf_drm_gem_put_pages(struct drm_gem_object *obj, struct page **pages,
			  bool dirty, bool accessed);

/* O 4.19 nao tem drm_gem_object.resv: vem do objeto shmem. */
struct reservation_object *pf_gem_resv(struct drm_gem_object *obj);

/* drm_gem.c do 5.4, sem equivalente no 4.19. */
int drm_gem_lock_reservations(struct drm_gem_object **objs, int count,
			      struct ww_acquire_ctx *acquire_ctx);
void drm_gem_unlock_reservations(struct drm_gem_object **objs, int count,
				 struct ww_acquire_ctx *acquire_ctx);
int drm_gem_objects_lookup(struct drm_file *filp, void __user *bo_handles,
			   int count, struct drm_gem_object ***objs_out);

signed long drm_timeout_abs_to_jiffies(int64_t timeout_nsec);

struct dma_fence;
int drm_gem_fence_array_add(struct xarray *fence_array, struct dma_fence *fence);
int drm_gem_fence_array_add_implicit(struct xarray *fence_array,
				     struct drm_gem_object *obj, bool write);

/*
 * O DT do fabricante nomeia as IRQs "GPU", "MMU", "JOB" (maiusculas);
 * o panfrost pede "gpu", "mmu", "job". Tenta os dois.
 */
#include <linux/platform_device.h>
#include <linux/string.h>
#include <linux/ctype.h>
static inline int pf_platform_get_irq_byname(struct platform_device *pdev,
					     const char *name)
{
	char up[8];
	int i, irq;

	irq = platform_get_irq_byname(pdev, name);
	if (irq > 0)
		return irq;
	for (i = 0; name[i] && i < (int)sizeof(up) - 1; i++)
		up[i] = toupper(name[i]);
	up[i] = 0;
	return platform_get_irq_byname(pdev, up);
}

#endif
