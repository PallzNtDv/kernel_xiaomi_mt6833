// SPDX-License-Identifier: GPL-2.0
/* Copyright 2019 Collabora ltd. */

#include <linux/devfreq.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>

#include "panfrost_device.h"
#include "panfrost_devfreq.h"
#include "panfrost_mtk.h"

/*
 * MT6833: nao ha clock nem regulador da GPU no DT; a frequencia (e a tensao
 * que vem junto na tabela do fabricante) e trocada pelo gpufreq. Os OPPs do
 * devfreq saem da tabela dele, montada em panfrost_devfreq_init(), e o
 * resto (medicao de ocupacao, governador) e o do upstream 5.15.
 */

/*
 * O gpufreq do MT6833 tem 34 OPPs a cada ~15 MHz. O devfreq usa um a cada
 * PF_OPP_STEP (mais o ultimo, a frequencia minima): a granularidade segue
 * boa e a tabela de transicoes do sysfs (N x N) fica pequena.
 */
#define PF_OPP_STEP 3

static bool panfrost_devfreq_opp_used(unsigned int i, unsigned int n)
{
	return i % PF_OPP_STEP == 0 || i == n - 1;
}

static void panfrost_devfreq_update_utilization(struct panfrost_devfreq *pfdevfreq)
{
	ktime_t now, last;

	now = ktime_get();
	last = pfdevfreq->time_last_update;

	if (pfdevfreq->busy_count > 0)
		pfdevfreq->busy_time += ktime_sub(now, last);
	else
		pfdevfreq->idle_time += ktime_sub(now, last);

	pfdevfreq->time_last_update = now;
}

static int panfrost_devfreq_target(struct device *dev, unsigned long *freq,
				   u32 flags)
{
	struct panfrost_device *pfdev = dev_get_drvdata(dev);
	struct dev_pm_opp *opp;
	unsigned long target_rate;
	unsigned int i, n = panfrost_mtk_opp_count();

	opp = devfreq_recommended_opp(dev, freq, flags);
	if (IS_ERR(opp))
		return PTR_ERR(opp);

	target_rate = dev_pm_opp_get_freq(opp);
	dev_pm_opp_put(opp);

	for (i = 0; i < n; i++)
		if (panfrost_mtk_opp_freq(i) == target_rate)
			break;
	if (i == n)
		return -EINVAL;

	panfrost_mtk_set_opp(pfdev, i);
	/* O gpufreq pode limitar por temperatura/bateria: vale o que ficou. */
	pfdev->pfdevfreq.cur_freq = panfrost_mtk_powered(pfdev) ?
				    panfrost_mtk_cur_freq() : target_rate;
	*freq = pfdev->pfdevfreq.cur_freq;

	return 0;
}

static void panfrost_devfreq_reset(struct panfrost_devfreq *pfdevfreq)
{
	pfdevfreq->busy_time = 0;
	pfdevfreq->idle_time = 0;
	pfdevfreq->time_last_update = ktime_get();
}

static int panfrost_devfreq_get_dev_status(struct device *dev,
					   struct devfreq_dev_status *status)
{
	struct panfrost_device *pfdev = dev_get_drvdata(dev);
	struct panfrost_devfreq *pfdevfreq = &pfdev->pfdevfreq;
	unsigned long irqflags;

	status->current_frequency = pfdevfreq->cur_freq;

	spin_lock_irqsave(&pfdevfreq->lock, irqflags);

	panfrost_devfreq_update_utilization(pfdevfreq);

	status->total_time = ktime_to_ns(ktime_add(pfdevfreq->busy_time,
						   pfdevfreq->idle_time));

	status->busy_time = ktime_to_ns(pfdevfreq->busy_time);

	panfrost_devfreq_reset(pfdevfreq);

	spin_unlock_irqrestore(&pfdevfreq->lock, irqflags);

	return 0;
}

static int panfrost_devfreq_get_cur_freq(struct device *dev, unsigned long *freq)
{
	struct panfrost_device *pfdev = dev_get_drvdata(dev);

	*freq = pfdev->pfdevfreq.cur_freq;
	return 0;
}

static struct devfreq_dev_profile panfrost_devfreq_profile = {
	.polling_ms = 50, /* ~3 frames */
	.target = panfrost_devfreq_target,
	.get_dev_status = panfrost_devfreq_get_dev_status,
	.get_cur_freq = panfrost_devfreq_get_cur_freq,
};

static void panfrost_devfreq_remove_opps(struct panfrost_device *pfdev)
{
	struct device *dev = &pfdev->pdev->dev;
	unsigned int i, n = panfrost_mtk_opp_count();

	for (i = 0; i < n; i++)
		if (panfrost_devfreq_opp_used(i, n))
			dev_pm_opp_remove(dev, panfrost_mtk_opp_freq(i));
}

int panfrost_devfreq_init(struct panfrost_device *pfdev)
{
	struct device *dev = &pfdev->pdev->dev;
	struct panfrost_devfreq *pfdevfreq = &pfdev->pfdevfreq;
	struct devfreq *devfreq;
	unsigned int i, used = 0, n = panfrost_mtk_opp_count();
	int ret;

	if (!n) /* gpufreq sem tabela: segue sem devfreq */
		return 0;

	for (i = 0; i < n; i++) {
		if (!panfrost_devfreq_opp_used(i, n))
			continue;
		used++;
		ret = dev_pm_opp_add(dev, panfrost_mtk_opp_freq(i), 0);
		if (ret && ret != -EEXIST) {
			panfrost_devfreq_remove_opps(pfdev);
			return ret;
		}
	}
	pfdevfreq->opp_of_table_added = true;

	spin_lock_init(&pfdevfreq->lock);

	panfrost_devfreq_reset(pfdevfreq);

	pfdevfreq->cur_freq = panfrost_mtk_cur_freq();
	panfrost_devfreq_profile.initial_freq = pfdevfreq->cur_freq;

	/*
	 * Setup default thresholds for the simple_ondemand governor.
	 * The values are chosen based on experiments.
	 */
	pfdevfreq->gov_data.upthreshold = 45;
	pfdevfreq->gov_data.downdifferential = 5;

	devfreq = devm_devfreq_add_device(dev, &panfrost_devfreq_profile,
					  DEVFREQ_GOV_SIMPLE_ONDEMAND,
					  &pfdevfreq->gov_data);
	if (IS_ERR(devfreq)) {
		DRM_DEV_ERROR(dev, "Couldn't initialize GPU devfreq\n");
		panfrost_devfreq_remove_opps(pfdev);
		return PTR_ERR(devfreq);
	}
	pfdevfreq->devfreq = devfreq;

	dev_info(dev, "devfreq: %u de %u OPPs do gpufreq, %lu-%lu MHz\n", used, n,
		 panfrost_mtk_opp_freq(n - 1) / 1000000,
		 panfrost_mtk_opp_freq(0) / 1000000);
	return 0;
}

void panfrost_devfreq_fini(struct panfrost_device *pfdev)
{
	if (pfdev->pfdevfreq.opp_of_table_added)
		panfrost_devfreq_remove_opps(pfdev);
}

void panfrost_devfreq_resume(struct panfrost_device *pfdev)
{
	struct panfrost_devfreq *pfdevfreq = &pfdev->pfdevfreq;

	if (!pfdevfreq->devfreq)
		return;

	panfrost_devfreq_reset(pfdevfreq);

	devfreq_resume_device(pfdevfreq->devfreq);
}

void panfrost_devfreq_suspend(struct panfrost_device *pfdev)
{
	struct panfrost_devfreq *pfdevfreq = &pfdev->pfdevfreq;

	if (!pfdevfreq->devfreq)
		return;

	devfreq_suspend_device(pfdevfreq->devfreq);
}

void panfrost_devfreq_record_busy(struct panfrost_devfreq *pfdevfreq)
{
	unsigned long irqflags;

	if (!pfdevfreq->devfreq)
		return;

	spin_lock_irqsave(&pfdevfreq->lock, irqflags);

	panfrost_devfreq_update_utilization(pfdevfreq);

	pfdevfreq->busy_count++;

	spin_unlock_irqrestore(&pfdevfreq->lock, irqflags);
}

void panfrost_devfreq_record_idle(struct panfrost_devfreq *pfdevfreq)
{
	unsigned long irqflags;

	if (!pfdevfreq->devfreq)
		return;

	spin_lock_irqsave(&pfdevfreq->lock, irqflags);

	panfrost_devfreq_update_utilization(pfdevfreq);

	WARN_ON(--pfdevfreq->busy_count < 0);

	spin_unlock_irqrestore(&pfdevfreq->lock, irqflags);
}
