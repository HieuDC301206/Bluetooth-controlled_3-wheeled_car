#include "sdk_project_config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

volatile int exit_code = 0;

/* --- CẤU HÌNH LPUART --- */
#define MY_LPUART_INSTANCE      INST_LPUART_LPUART_1
#define MY_LPUART_CONFIG        lpUartInitConfig1
#define MY_LPUART_STATE         lpUartState1

#define TIMEOUT                 500U
#define MAX_PWM                 32768U  // Định nghĩa ngưỡng PWM tối đa (100% Duty Cycle)

/* --- BIẾN TOÀN CỤC --- */
uint8_t rxByte;
int32_t currentSpeedPercent = 40; // Khởi tạo mức mặc định an toàn là 40%
uint16_t mappedDutyCycle = 13107; // 40% của 32768

/* Bộ đệm (Buffer) để nhận chuỗi lệnh */
#define MAX_BUFFER_SIZE 32
char rxBuffer[MAX_BUFFER_SIZE];
uint8_t rxIndex = 0;

bool isMoving = false;

/* =========================================================================
 * KHAI BÁO CÁC HÀM XỬ LÝ
 * ========================================================================= */
void System_Init(void);
void Motor_Init(void);
void Motor_SetPWM(uint16_t left_fwd, uint16_t left_rev, uint16_t right_fwd, uint16_t right_rev);
void Motor_Control(char command);
void Update_Speed(int32_t newSpeed);
void Process_Command(const char* cmd_str);

/* =========================================================================
 * HÀM MAIN CHÍNH
 * ========================================================================= */
int main(void)
{
    status_t uartStatus;
    uint32_t bytesRemaining;

    System_Init();
    Motor_Init();

    /* Bắt đầu nhận byte đầu tiên (Non-blocking) */
    LPUART_DRV_ReceiveData(MY_LPUART_INSTANCE, &rxByte, 1U);

    for (;;)
    {
        uartStatus = LPUART_DRV_GetReceiveStatus(MY_LPUART_INSTANCE, &bytesRemaining);

        if (uartStatus == STATUS_SUCCESS)
        {
            char c = (char)rxByte;
            char cmd_upper = toupper(c);

            /* --- CƠ CHẾ KIỂM TRA NHANH KÝ TỰ ĐIỀU HƯỚNG TỪ APP --- */
            if (cmd_upper == 'F' || cmd_upper == 'B' || cmd_upper == 'L' || cmd_upper == 'R' || cmd_upper == 'S')
            {
                Motor_Control(cmd_upper);
                rxIndex = 0; // Xóa buffer rác phòng hờ nếu có dữ liệu trước đó
            }
            /* --- CƠ CHẾ XỬ LÝ CHUỖI DÀI HOẶC CHUỖI SỐ TỐC ĐỘ --- */
            else if (c == '\n' || c == '\r')
            {
                if (rxIndex > 0)
                {
                    rxBuffer[rxIndex] = '\0';  // Đóng chuỗi hợp lệ
                    Process_Command(rxBuffer); // Chuyển chuỗi đi phân tích tốc độ hoặc lệnh chữ
                    rxIndex = 0;               // Reset buffer cho lần nhận tiếp theo
                }
            }
            else
            {
                /* Lưu ký tự vào bộ đệm buffer nếu chưa vượt quá độ dài tối đa */
                if (rxIndex < (MAX_BUFFER_SIZE - 1))
                {
                    rxBuffer[rxIndex++] = cmd_upper;
                }
            }

            // Tiếp tục lắng nghe byte tiếp theo lập tức để không bỏ lỡ dữ liệu UART
            LPUART_DRV_ReceiveData(MY_LPUART_INSTANCE, &rxByte, 1U);
        }
    }

    for(;;) { if(exit_code != 0) { break; } }
    return exit_code;
}

/* =========================================================================
 * ĐỊNH NGHĨA CÁC HÀM CHI TIẾT
 * ========================================================================= */

void System_Init(void)
{
    CLOCK_SYS_Init(g_clockManConfigsArr, CLOCK_MANAGER_CONFIG_CNT, g_clockManCallbacksArr, CLOCK_MANAGER_CALLBACK_CNT);
    CLOCK_SYS_UpdateConfiguration(0U, CLOCK_MANAGER_POLICY_AGREEMENT);
    PINS_DRV_Init(NUM_OF_CONFIGURED_PINS0, g_pin_mux_InitConfigArr0);
    LPUART_DRV_Init(MY_LPUART_INSTANCE, &MY_LPUART_STATE, &MY_LPUART_CONFIG);
}

void Motor_Init(void)
{
    static ftm_state_t ftm1StateStruct;
    static ftm_state_t ftm2StateStruct;

    FTM_DRV_Init(INST_FLEXTIMER_PWM_1, &flexTimer_pwm_1_InitConfig, &ftm1StateStruct);
    FTM_DRV_InitPwm(INST_FLEXTIMER_PWM_1, &flexTimer_pwm_1_PwmConfig);

    FTM_DRV_Init(INST_FLEXTIMER_PWM_2, &flexTimer_pwm_2_InitConfig, &ftm2StateStruct);
    FTM_DRV_InitPwm(INST_FLEXTIMER_PWM_2, &flexTimer_pwm_2_PwmConfig);

    Motor_SetPWM(0, 0, 0, 0);
}

void Motor_SetPWM(uint16_t left_fwd, uint16_t left_rev, uint16_t right_fwd, uint16_t right_rev)
{
    FTM_DRV_UpdatePwmChannel(INST_FLEXTIMER_PWM_1, 4U, FTM_PWM_UPDATE_IN_DUTY_CYCLE, left_fwd, 0U, true);
    FTM_DRV_UpdatePwmChannel(INST_FLEXTIMER_PWM_1, 5U, FTM_PWM_UPDATE_IN_DUTY_CYCLE, left_rev, 0U, true);

    FTM_DRV_UpdatePwmChannel(INST_FLEXTIMER_PWM_2, 2U, FTM_PWM_UPDATE_IN_DUTY_CYCLE, right_fwd, 0U, true);
    FTM_DRV_UpdatePwmChannel(INST_FLEXTIMER_PWM_2, 1U, FTM_PWM_UPDATE_IN_DUTY_CYCLE, right_rev, 0U, true);
}

void Motor_Control(char command)
{
    switch (command)
    {
        case 'F': // TIẾN
        {
            // Tăng tốc độ đi thẳng lên 15%, giới hạn tối đa không vượt qua MAX_PWM
            uint32_t boostSpeed = (uint32_t)mappedDutyCycle * 115 / 100;
            if (boostSpeed > MAX_PWM)
            {
                boostSpeed = MAX_PWM;
            }
            Motor_SetPWM((uint16_t)boostSpeed, 0, (uint16_t)boostSpeed, 0);
            isMoving = true;
            break;
        }
        case 'B': // LÙI
            Motor_SetPWM(0, mappedDutyCycle, 0, mappedDutyCycle);
            isMoving = true;
            break;
        case 'L': // XOAY TRÁI (Bánh trái lùi, Bánh phải tiến giúp rẽ mượt tại chỗ)
            Motor_SetPWM(0, mappedDutyCycle, mappedDutyCycle, 0);
            isMoving = true;
            break;
        case 'R': // XOAY PHẢI (Bánh trái tiến, Bánh phải lùi)
            Motor_SetPWM(mappedDutyCycle, 0, 0, mappedDutyCycle);
            isMoving = true;
            break;
        case 'S': // DỪNG
        default:
            // PHANH ĐỘNG CƠ BẰNG (Short-Brake)
            // Đưa tất cả các chân điều khiển lên HIGH (MAX_PWM) thay vì LOW để ngàm cứng trục motor
            Motor_SetPWM(MAX_PWM, MAX_PWM, MAX_PWM, MAX_PWM);
            isMoving = false;
            break;
    }
}

void Update_Speed(int32_t newSpeed)
{
    // Bắt lỗi ngoại lệ cho app Bluetooth Control chuẩn (Gửi 'q' thay cho 10)
    if (newSpeed == 'Q') newSpeed = 10;

    // Giới hạn giá trị của thanh gạt cứng từ 1 đến 10
    if (newSpeed < 1) newSpeed = 1;
    if (newSpeed > 10) newSpeed = 10;

    // CÔNG THỨC ÁNH XẠ CHUẨN: Mức 1 (40%) tới Mức 10 (100%)
    // (newSpeed - 1) * 60 / 9 sẽ cho ra dải từ 0 đến 60. Cộng thêm mốc 40 sẽ ra 40 -> 100
    currentSpeedPercent = 40 + ((newSpeed - 1) * 60) / 9;

    // Tính toán xung Duty Cycle (100% ứng với 32768)
    mappedDutyCycle = (currentSpeedPercent * MAX_PWM) / 100;

    // Gửi phản hồi ngược lại điện thoại qua Bluetooth
    char rsp[32];
    sprintf(rsp, "Spd: %d%%\r\n", (int)currentSpeedPercent);
    LPUART_DRV_SendDataBlocking(MY_LPUART_INSTANCE, (uint8_t *)rsp, strlen(rsp), TIMEOUT);
}

void Process_Command(const char* cmd_str)
{
    // 1. Tương thích dự phòng cho lệnh đơn nằm trong chuỗi dài
    if (strlen(cmd_str) == 1)
    {
        char cmd = cmd_str[0];
        if (cmd == 'F' || cmd == 'B' || cmd == 'L' || cmd == 'R' || cmd == 'S')
        {
            Motor_Control(cmd);
            return;
        }

        // Bắt sự kiện gửi phím tốc độ 1 ký tự
        if (cmd == 'Q') {
            Update_Speed(10);
            return;
        }
    }

    // 2. Chỉnh tốc độ (Xử lý thanh gạt hoặc phím số gửi từ app)
    bool isNumber = true;
    for (int i = 0; i < (int)strlen(cmd_str); i++) {
        if (!isdigit((unsigned char)cmd_str[i])) {
            isNumber = false;
            break;
        }
    }

    if (isNumber && strlen(cmd_str) > 0) {
        Update_Speed(atoi(cmd_str));
        return;
    }

    // 3. Dự phòng phân tích text không dấu tiếng Việt
    if (strstr(cmd_str, "TIEN") != NULL)      Motor_Control('F');
    else if (strstr(cmd_str, "LUI") != NULL)  Motor_Control('B');
    else if (strstr(cmd_str, "TRAI") != NULL) Motor_Control('L');
    else if (strstr(cmd_str, "PHAI") != NULL) Motor_Control('R');
    else if (strstr(cmd_str, "DUNG") != NULL) Motor_Control('S');
}
