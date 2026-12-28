#include <stdbool.h>

#include "stm32f4xx_hal.h"
#include "boot_jump.h"
#include "memory.h"

/* 停止并清理 SysTick */
static void boot_stop_systick(void) {
    /* 停止 SysTick 计数和 SysTick 中断 */
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL  = 0U;

    /* 清除已经 pending 的 SysTick(必要) 和 PendSV(可选，PendSV 的清理在裸机环境下没有必要，裸机不会使用 PendSV 切换上下文) */
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
}

/* 禁用所有外部中断并清除 pending 状态 */
static void boot_disable_and_clear_nvic(void) {
    /* 读取硬件实现了多少组 NVIC 寄存器 */
    const uint32_t register_count = ((SCnSCB->ICTR & SCnSCB_ICTR_INTLINESNUM_Msk) >> SCnSCB_ICTR_INTLINESNUM_Pos) + 1U;
    /* 依次关闭和清除这些寄存器所控制的 IRQ 和 IRQ的pending (W1C Write 1 to Clear) */
    for (uint32_t index = 0U; index < register_count; ++index) {
        NVIC->ICER[index] = 0xFFFFFFFFU;
        NVIC->ICPR[index] = 0xFFFFFFFFU;
    }
}

/* 恢复基础时钟配置并复位 AHB/APB 外设 */
static bool boot_deinit_hal(void) {
    if (HAL_RCC_DeInit() != HAL_OK) {
        return false;
    }
    if (HAL_DeInit() != HAL_OK) {
        return false;
    }
    return true;
}

/* 将异常向量表切换到 APP */
static void boot_set_app_vector_table(uint32_t next_run) {
    /* 重新定向VTOR 即app的向量表 */
    SCB->VTOR = (next_run == 1) ? (uint32_t)APP1_FLASH_START : (uint32_t)APP2_FLASH_START;

    /* 确保寄存器写入在继续执行前生效 */
    __DSB();
    /* 刷新指令流水线，使后续指令在新的系统状态下重新取指执行 (冲刷流水线，保证 ISB 之后的指令（以及后续异常响应路径）是在新 VTOR 的上下文里重新取指/执行的)*/
    __ISB();
}

__attribute__((naked, __noreturn__))    // naked 防止编译器生成序言/尾声，破坏手工切栈，不带此参数的话就会出现 编译器把参数压入栈中，需要时再从栈中去除 但是问题是该汇编函数会切换栈 导致读取的时候出现错误
static void boot_handoff(uint32_t initial_msp, uint32_t reset_handler) {
    __asm volatile(
        /* 恢复为特权线程模式，并选择 MSP (可选 裸机环境下 始终是 特权级线程模式+MSP) */
        "movs r2, #0       \n"
        "msr control, r2   \n"

        /* 清除中断与 Fault 的优先级屏蔽 (可选) */
        "msr basepri, r2   \n"  // 优先级屏蔽寄存器 非 0 时会屏蔽优先级数值不低于它的可屏蔽中断
        "msr faultmask, r2 \n"  // Fault 屏蔽寄存器 置 1 后除 NMI 外很多异常/Fault 会被屏蔽

        /* 从这里开始，栈已经属于 APP (设置SP) */
        "msr msp, r0       \n"

        /* 恢复普通可屏蔽中断 (必须，因为上层调用者使用了 __disable_irq() 屏蔽了所有普通中断)*/
        "msr primask, r2   \n"

        /* 让特殊寄存器的修改对后续执行立即生效 */
        "isb               \n"  // 此处 isb 作用的机制和 __ISB() 这个函数一致

        /* 跳转到 APP Reset_Handler，不保存返回地址 */
        "bx r1             \n"
    );
}

noreturn void boot_jump_to_application(const boot_image_vector_table_t *vector_table) {
    /* 趁 Bootloader 环境仍完整，先保存已经验证过的 APP 入口信息 后续不再读取 vector_table */
    const uint32_t initial_msp = vector_table->initial_msp;
    const uint32_t reset_handler = vector_table->reset_handler;
    const uint32_t next_run = vector_table->next_run;

    /* HAL_RCC_DeInit() 可能依赖 HAL tick，因此必须在关闭中断和停止 SysTick 之前执行 */
    if (!boot_deinit_hal()) {
        NVIC_SystemReset();
    }

    /* 从此处开始禁止普通中断，避免清理期间进入Bootloader 的中断处理函数 */
    __disable_irq();
    boot_stop_systick();
    boot_disable_and_clear_nvic();

    /* NVIC 已清理、普通中断已屏蔽后，再把异常向量表交给 APP */
    boot_set_app_vector_table(next_run);

    /* 进入裸汇编函数：恢复特殊寄存器、设置 APP MSP，最后跳转 Reset_Handler */
    boot_handoff(initial_msp, reset_handler);
}