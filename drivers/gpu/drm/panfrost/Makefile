# Panfrost para o kernel 4.19 do xiaomi-thunder:
# drm_sched do 5.4 e panfrost do 5.4 com o hardware do 6.12.
ccflags-y += -I$(srctree)/$(src)/include -include $(srctree)/$(src)/include/pf/compat.h

obj-$(CONFIG_DRM_PANFROST) += gpu-sched.o panfrost.o

gpu-sched-y := sched/sched_main.o sched/sched_fence.o sched/sched_entity.o

panfrost-y := \
	panfrost/panfrost_drv.o \
	panfrost/panfrost_device.o \
	panfrost/panfrost_devfreq.o \
	panfrost/panfrost_gem.o \
	panfrost/panfrost_gem_shrinker.o \
	panfrost/panfrost_gpu.o \
	panfrost/panfrost_job.o \
	panfrost/panfrost_mmu.o \
	panfrost/panfrost_perfcnt.o \
	panfrost/drm_gem_shmem_helper.o \
	panfrost/io-pgtable-arm.o \
	panfrost/panfrost_mtk.o \
	panfrost/pf_compat.o
