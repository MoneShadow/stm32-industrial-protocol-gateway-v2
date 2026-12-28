#include <stdio.h>
#include <errno.h> // 需要用到 errno
#include "usart.h" // 包含你的串口句柄，例如 huart1

// 有些环境可能未定义这两个宏，保险起见手动定义
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif
#ifndef STDERR_FILENO
#define STDERR_FILENO 2
#endif

/**
 * @brief  重定向 printf 输出到串口 (GCC/Newlib)
 * @param  file: 文件描述符 (1 表示 stdout，2 表示 stderr)
 * @param  ptr:  指向要发送数据的缓冲区指针
 * @param  len:  要发送的数据长度
 * @retval 成功发送的字节数，失败返回 -1
 */
int _write(int file, char *ptr, int len)
{
    // 只处理标准输出 (stdout) 和标准错误 (stderr)
    if (file == STDOUT_FILENO || file == STDERR_FILENO)
    {
        // 一次性发送整个数据块，比逐字节发送效率更高
        HAL_UART_Transmit(&huart1, (uint8_t*)ptr, len, HAL_MAX_DELAY);
        return len;
    }
    
    // 对于其他文件描述符，返回错误
    errno = EBADF;
    return -1;
}