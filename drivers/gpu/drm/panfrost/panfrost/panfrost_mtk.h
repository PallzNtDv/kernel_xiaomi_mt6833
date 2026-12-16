/* SPDX-License-Identifier: GPL-2.0 */
/* Cola do panfrost com o gpufreq da MediaTek (MT6833). */
#ifndef __PANFROST_MTK_H__
#define __PANFROST_MTK_H__

struct panfrost_device;

int panfrost_mtk_init(struct panfrost_device *pfdev);
void panfrost_mtk_power_on(struct panfrost_device *pfdev);
void panfrost_mtk_power_off(struct panfrost_device *pfdev);
bool panfrost_mtk_powered(struct panfrost_device *pfdev);

unsigned int panfrost_mtk_opp_count(void);
unsigned long panfrost_mtk_opp_freq(unsigned int idx);
unsigned long panfrost_mtk_cur_freq(void);
void panfrost_mtk_set_opp(struct panfrost_device *pfdev, unsigned int idx);

#endif
