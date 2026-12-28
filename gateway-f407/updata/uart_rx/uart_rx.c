#include "uart_rx.h"

#include <stddef.h>

#if (UART_RX_DMA_BUFFER_SIZE < 2U) || (UART_RX_DMA_BUFFER_SIZE > 65535U)
#error "UART_RX_DMA_BUFFER_SIZE must be in range [2, 65535]"
#endif

static UART_HandleTypeDef *s_huart;
static uint8_t s_dma_buffer[UART_RX_DMA_BUFFER_SIZE];
static volatile uint32_t s_error_count;
static volatile uint32_t s_last_error_code;
static volatile uint32_t s_error_flags;
static volatile bool s_active;
static uart_rx_data_handler_t s_data_handler;

/**
  * @brief  启动一次空闲中断 + DMA 接收
  * @retval bool true: 启动成功; false: 句柄为空或 HAL 返回错误
  * @note   先置 active 再调用 HAL，避免主循环轮询和中断回调同时重复启动
  */
static bool uart_rx_arm(void)
{
    if (s_huart == NULL) {
        return false;
    }

    s_active = true;
    if (HAL_UARTEx_ReceiveToIdle_DMA(s_huart,
                                     s_dma_buffer,
                                     (uint16_t)UART_RX_DMA_BUFFER_SIZE) != HAL_OK) {
        s_active = false;
        return false;
    }
    return true;
}

/**
  * @brief  注册 UART 接收数据处理器
  * @param  handler 数据处理器；传 NULL 表示丢弃收到的数据
  * @retval void
  * @note   处理器在 UART 中断/DMA 回调上下文中被调用，必须快速返回；
  *         建议在 uart_rx_init() 之前注册
  */
void uart_rx_set_data_handler(uart_rx_data_handler_t handler)
{
    s_data_handler = handler;
}

/**
  * @brief  初始化 UART 空闲中断 + DMA 接收
  * @param  huart 已经完成 MX_USARTx_UART_Init() 的 UART 句柄
  * @retval bool true: 启动成功; false: 参数为空或启动失败
  * @note   不初始化环形缓存；缓存/协议状态由注册的数据处理器负责初始化
  */
bool uart_rx_init(UART_HandleTypeDef *huart)
{
    if (huart == NULL) {
        return false;
    }

    s_huart = huart;
    s_error_count = 0U;
    s_last_error_code = 0U;
    s_error_flags = 0U;
    s_active = false;

    return uart_rx_arm();
}

/**
  * @brief  重新启动空闲中断 + DMA 接收
  * @retval bool true: 启动成功; false: 句柄为空或 HAL 返回错误
  * @note   一般由 uart_rx_init()/错误恢复逻辑调用，业务层不需要主动调用
  */
bool uart_rx_start(void)
{
    return uart_rx_arm();
}

/**
  * @brief  UART 接收异常恢复轮询
  * @retval void
  * @note   在主循环调用；只有接收未处于 active 状态时才尝试重新启动 DMA
  */
void uart_rx_poll(void)
{
    if (s_huart != NULL && !s_active) {
        (void)uart_rx_arm();
    }
}

/**
  * @brief  HAL 接收事件回调，把收到的数据块交给已注册的数据处理器
  * @param  huart 触发事件的 UART 句柄
  * @param  size  本次收到的字节数
  * @retval void
  * @note   必须从 HAL_UARTEx_RxEventCallback() 中调用；
  *         只处理 uart_rx_init() 注册的 UART，其它 UART 会被忽略
  */
void uart_rx_on_rx_event(UART_HandleTypeDef *huart, uint16_t size)
{
    if (huart != s_huart) {
        return;
    }

    /*
     * DMA 半传输事件时数据只到一半，继续等 IDLE 或传输完成事件；
     * 否则会在半包处提前搬运，后面的数据还要再处理一次。
     */
    if (HAL_UARTEx_GetRxEventType(huart) == HAL_UART_RXEVENT_HT) {
        return;
    }

    if (size > (uint16_t)UART_RX_DMA_BUFFER_SIZE) {
        size = (uint16_t)UART_RX_DMA_BUFFER_SIZE;
    }
    if (size > 0U && s_data_handler != NULL) {
        s_data_handler(s_dma_buffer, (size_t)size);
    }

    /* 本次 DMA 已经结束，重新 arm 下一次接收。 */
    (void)uart_rx_arm();
}

/**
  * @brief  HAL 接收错误回调，记录错误并尝试重新启动 DMA
  * @param  huart 触发错误的 UART 句柄
  * @retval void
  * @note   必须从 HAL_UART_ErrorCallback() 中调用
  */
void uart_rx_on_error(UART_HandleTypeDef *huart)
{
    if (huart != s_huart) {
        return;
    }

    s_error_count++;
    s_last_error_code = huart->ErrorCode;
    s_error_flags |= huart->ErrorCode;
    s_active = false;
    (void)uart_rx_arm();
}

/**
  * @brief  停止 UART DMA 接收
  * @retval void
  * @note   跳转 APP、进入低功耗或重新初始化 UART 前调用
  */
void uart_rx_abort(void)
{
    if (s_huart != NULL) {
        (void)HAL_UART_AbortReceive(s_huart);
    }
    s_active = false;
}

/**
  * @brief  停止接收并解除 UART 句柄绑定
  * @retval void
  */
void uart_rx_deinit(void)
{
    uart_rx_abort();
    s_huart = NULL;
}

/**
  * @brief  获取 UART 接收错误累计次数
  * @retval uint32_t 错误次数
  */
uint32_t uart_rx_error_count(void)
{
    return s_error_count;
}

/**
  * @brief  获取最近一次 UART 错误的错误码
  * @retval uint32_t HAL_UART_ERROR_xxx 组合；无错误时为 0
  */
uint32_t uart_rx_last_error_code(void)
{
    return s_last_error_code;
}

/**
  * @brief  获取所有 UART 错误码的按位或
  * @retval uint32_t 累计出现过的 HAL_UART_ERROR_xxx 组合
  * @note   用于统计出现过哪些类型的错误（PE/NE/FE/ORE/DMA）
  */
uint32_t uart_rx_error_flags(void)
{
    return s_error_flags;
}

/**
  * @brief  查询接收是否处于 active 状态
  * @retval bool true: DMA 正在接收; false: 未启动或已停止
  */
bool uart_rx_is_active(void)
{
    return s_active;
}
