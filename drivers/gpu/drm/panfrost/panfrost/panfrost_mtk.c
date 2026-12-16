// SPDX-License-Identifier: GPL-2.0
/*
 * Cola do panfrost com o gpufreq da MediaTek (MT6833, xiaomi-thunder).
 *
 * O kernel do fabricante nao descreve clock, regulador nem power domain no
 * no da GPU: quem liga o MFG (MTCMOS MFG0..3, clock BG3D e buck VGPU) e
 * troca de frequencia e o driver gpufreq, pelas mesmas chamadas que o kbase
 * fazia em pm_callback_power_on/off_nolock() e na commit de DVFS. Aqui ficam
 * as duas coisas:
 *
 *  - energia: ligar/desligar o MFG de forma idempotente (o gpufreq conta
 *    ligacoes em g_power_count e dispara gpu_assert se ficar negativo);
 *  - frequencia: a tabela de OPP do gpufreq vira OPPs do devfreq, e o
 *    alvo escolhido vai para mt_gpufreq_target(idx, KIR_POLICY), que ja
 *    respeita os limites de temperatura e bateria do fabricante.
 */

#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/platform_device.h>

#include "panfrost_device.h"
#include "panfrost_mtk.h"
#include "panfrost_regs.h"

/* Valores de enum mt_power_state/mt_cg_state/mt_mtcmos_state/mt_buck_state. */
#define PF_MTK_ON	1
#define PF_MTK_OFF	0
/* enum mt_gpufreq_kicker: KIR_POLICY (indice relativo ao segmento). */
#define PF_MTK_KIR_POLICY	8

#ifdef PF_MTK_ADDR_PARAMS
/*
 * Teste como modulo externo sobre um kernel que nao exporta estas funcoes:
 * os enderecos chegam por parametro, lidos do /proc/kallsyms no insmod.
 */
static unsigned long mtk_power_control, mtk_set_timestamp, mtk_set_gpm,
		     mtk_get_cur_freq, mtk_target, mtk_table_num, mtk_freq_by_idx,
		     mtk_check_bus_idle;
module_param(mtk_power_control, ulong, 0400);
module_param(mtk_set_timestamp, ulong, 0400);
module_param(mtk_set_gpm, ulong, 0400);
module_param(mtk_get_cur_freq, ulong, 0400);
module_param(mtk_target, ulong, 0400);
module_param(mtk_table_num, ulong, 0400);
module_param(mtk_freq_by_idx, ulong, 0400);
module_param(mtk_check_bus_idle, ulong, 0400);

#define mt_gpufreq_power_control(a, b, c, d) \
	((void (*)(int, int, int, int))mtk_power_control)(a, b, c, d)
#define mt_gpufreq_set_timestamp() ((void (*)(void))mtk_set_timestamp)()
#define mt_gpufreq_set_gpm() ((void (*)(void))mtk_set_gpm)()
#define mt_gpufreq_get_cur_freq() ((unsigned int (*)(void))mtk_get_cur_freq)()
#define mt_gpufreq_target(i, k) \
	((unsigned int (*)(unsigned int, int))mtk_target)(i, k)
#define mt_gpufreq_get_dvfs_table_num() \
	((unsigned int (*)(void))mtk_table_num)()
#define mt_gpufreq_get_freq_by_idx(i) \
	((unsigned int (*)(unsigned int))mtk_freq_by_idx)(i)
#define mt_gpufreq_check_bus_idle() ((void (*)(void))mtk_check_bus_idle)()

static bool panfrost_mtk_syms_ok(void)
{
	return mtk_power_control && mtk_set_timestamp && mtk_set_gpm &&
	       mtk_get_cur_freq && mtk_target && mtk_table_num &&
	       mtk_freq_by_idx && mtk_check_bus_idle;
}
#else
/* Exportadas pelo add-drm-panfrost-mt6833.patch. */
extern void mt_gpufreq_power_control(int power, int cg, int mtcmos, int buck);
extern void mt_gpufreq_set_timestamp(void);
extern void mt_gpufreq_set_gpm(void);
extern unsigned int mt_gpufreq_get_cur_freq(void);
extern unsigned int mt_gpufreq_target(unsigned int request_idx, int kicker);
extern unsigned int mt_gpufreq_get_dvfs_table_num(void);
extern unsigned int mt_gpufreq_get_freq_by_idx(unsigned int idx);
extern void mt_gpufreq_check_bus_idle(void);

static bool panfrost_mtk_syms_ok(void)
{
	return true;
}
#endif

/* O kbase so aplica a frequencia com o MFG ligado; aqui tambem. */
static void panfrost_mtk_apply_opp_locked(struct panfrost_device *pfdev)
{
	if (pfdev->mtk.powered && pfdev->mtk.opp >= 0)
		mt_gpufreq_target(pfdev->mtk.opp, PF_MTK_KIR_POLICY);
}

int panfrost_mtk_init(struct panfrost_device *pfdev)
{
	if (!panfrost_mtk_syms_ok()) {
		dev_err(pfdev->dev, "funcoes mt_gpufreq_* nao informadas\n");
		return -ENODEV;
	}
	mutex_init(&pfdev->mtk.lock);
	pfdev->mtk.powered = false;
	pfdev->mtk.opp = -1;
	return 0;
}

void panfrost_mtk_power_on(struct panfrost_device *pfdev)
{
	mutex_lock(&pfdev->mtk.lock);
	if (!pfdev->mtk.powered) {
		/* on,off / SWCG(BG3D) / MTCMOS / BUCK, na ordem do kbase */
		mt_gpufreq_power_control(PF_MTK_ON, PF_MTK_ON, PF_MTK_ON,
					 PF_MTK_ON);
		mt_gpufreq_set_timestamp();
		mt_gpufreq_set_gpm();
		WRITE_ONCE(pfdev->mtk.powered, true);
		panfrost_mtk_apply_opp_locked(pfdev);
	}
	mutex_unlock(&pfdev->mtk.lock);
}

static void panfrost_mtk_quiesce_irqs(struct panfrost_device *pfdev)
{
	struct platform_device *pdev = to_platform_device(pfdev->dev);
	static const char * const names[] = { "gpu", "job", "mmu" };
	int i, irq;

	writel(0, pfdev->iomem + GPU_INT_MASK);
	writel(0, pfdev->iomem + JOB_INT_MASK);
	writel(0, pfdev->iomem + MMU_INT_MASK);

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		irq = pf_platform_get_irq_byname(pdev, names[i]);
		if (irq > 0)
			synchronize_irq(irq);
	}
}

void panfrost_mtk_power_off(struct panfrost_device *pfdev)
{
	mutex_lock(&pfdev->mtk.lock);
	if (pfdev->mtk.powered) {
		/*
		 * Nenhum acesso a registrador da GPU depois daqui: os handlers
		 * de IRQ testam mtk.powered, e as mascaras zeradas mais o
		 * synchronize_irq garantem que nenhum esta no meio.
		 */
		panfrost_mtk_quiesce_irqs(pfdev);
		WRITE_ONCE(pfdev->mtk.powered, false);
		mt_gpufreq_check_bus_idle();
		mt_gpufreq_power_control(PF_MTK_OFF, PF_MTK_OFF, PF_MTK_OFF,
					 PF_MTK_OFF);
	}
	mutex_unlock(&pfdev->mtk.lock);
}

bool panfrost_mtk_powered(struct panfrost_device *pfdev)
{
	return READ_ONCE(pfdev->mtk.powered);
}

unsigned int panfrost_mtk_opp_count(void)
{
	int n = (int)mt_gpufreq_get_dvfs_table_num();

	return n > 0 ? n : 0;
}

/* Indice 0 e a frequencia mais alta; o gpufreq fala em kHz. */
unsigned long panfrost_mtk_opp_freq(unsigned int idx)
{
	return (unsigned long)mt_gpufreq_get_freq_by_idx(idx) * 1000;
}

unsigned long panfrost_mtk_cur_freq(void)
{
	return (unsigned long)mt_gpufreq_get_cur_freq() * 1000;
}

void panfrost_mtk_set_opp(struct panfrost_device *pfdev, unsigned int idx)
{
	mutex_lock(&pfdev->mtk.lock);
	pfdev->mtk.opp = idx;
	panfrost_mtk_apply_opp_locked(pfdev);
	mutex_unlock(&pfdev->mtk.lock);
}
