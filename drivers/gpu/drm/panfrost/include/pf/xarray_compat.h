/* SPDX-License-Identifier: GPL-2.0 */
/*
 * XArray minimo para o 4.19 (o XArray entrou no 4.20). Cobre so o que o
 * panfrost 5.15 e o drm_gem_fence_array_add fazem com job->deps: alocar no
 * menor indice livre, substituir, apagar por indice, iterar e destruir.
 * Os indices sao estaveis, como no XArray de verdade.
 */
#ifndef _PF_XARRAY_COMPAT_H_
#define _PF_XARRAY_COMPAT_H_

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>

struct xarray {
	void **slots;
	unsigned int n;		/* indices em uso: 0 .. n-1 */
	unsigned int cap;
};

struct xa_limit {
	u32 max;
	u32 min;
};

#define XA_FLAGS_ALLOC		0
#define xa_limit_32b		((struct xa_limit){ .max = UINT_MAX, .min = 0 })

static inline void xa_init_flags(struct xarray *xa, unsigned int flags)
{
	memset(xa, 0, sizeof(*xa));
}

static inline int xa_alloc(struct xarray *xa, u32 *id, void *entry,
			   struct xa_limit limit, gfp_t gfp)
{
	unsigned int i;

	for (i = limit.min; i < xa->n; i++) {
		if (!xa->slots[i]) {
			xa->slots[i] = entry;
			*id = i;
			return 0;
		}
	}
	if (xa->n > limit.max)
		return -EBUSY;
	if (xa->n == xa->cap) {
		unsigned int cap = xa->cap ? xa->cap * 2 : 8;
		void **slots = krealloc(xa->slots, cap * sizeof(*slots), gfp);

		if (!slots)
			return -ENOMEM;
		xa->slots = slots;
		xa->cap = cap;
	}
	i = max_t(unsigned int, xa->n, limit.min);
	while (xa->n < i)
		xa->slots[xa->n++] = NULL;
	xa->slots[xa->n++] = entry;
	*id = i;
	return 0;
}

static inline void *xa_store(struct xarray *xa, unsigned long index,
			     void *entry, gfp_t gfp)
{
	void *old;

	if (WARN_ON(index >= xa->n))
		return NULL;
	old = xa->slots[index];
	xa->slots[index] = entry;
	return old;
}

static inline void *xa_erase(struct xarray *xa, unsigned long index)
{
	void *old;

	if (index >= xa->n)
		return NULL;
	old = xa->slots[index];
	xa->slots[index] = NULL;
	return old;
}

static inline bool xa_empty(const struct xarray *xa)
{
	unsigned int i;

	for (i = 0; i < xa->n; i++)
		if (xa->slots[i])
			return false;
	return true;
}

static inline void xa_destroy(struct xarray *xa)
{
	kfree(xa->slots);
	memset(xa, 0, sizeof(*xa));
}

#define xa_for_each(xa, index, entry)					\
	for ((index) = 0; (index) < (xa)->n; (index)++)			\
		if (((entry) = (xa)->slots[index]) == NULL) {} else

#endif
