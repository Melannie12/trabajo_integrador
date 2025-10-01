#include "fsl_device_registers.h"
#include "fsl_debug_console.h"
#include "fsl_i2c.h"
#include "fsl_swm.h"
#include "fsl_sctimer.h"
#include "pin_mux.h"
#include "clock_config.h"
#include "peripherals.h" 
#include "board.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

// BH1750
#define BH1750_ADDR 0x5c

// GPIO para los botones S1 y S2 
#define S1 GPIO, 0, 16
#define S2 GPIO, 0, 25
// LED Tricolor 
#define LEDAZUL GPIO, 1, 1
#define LEDROJO GPIO, 1, 2

#define PWM_FREQ (1000)

// Estructura para la cola
typedef struct {
    uint8_t lux;
    uint8_t setpoint;
    uint8_t brillo_led;
} data_t;

QueueHandle_t queue;

//Medición de luz con el BH1750
void task_sensor(void *params) {
    while(1) {
        if(I2C_MasterStart(I2C1, BH1750_ADDR, kI2C_Read) == kStatus_Success) {
            uint8_t res[2] = {0};
            I2C_MasterReadBlocking(I2C1, res, 2, kI2C_TransferDefaultFlag);
            I2C_MasterStop(I2C1);

            float value_lux = ((res[0] << 8) + res[1]) / 1.2;
            int lux = (value_lux/30000)*100;

            data_t datos;
            datos.lux = lux;
            datos.setpoint = 0;     // (provisorio, se actualizará en otra tarea)
            datos.brillo_led = lux; // podrías mapear esto luego al PWM

            PRINTF("Porcentaje LUX : %d \r\n",(uint16_t) lux);
            PRINTF("LUX : %d \r\n",(uint16_t) value_lux);

            xQueueSend(queue, &datos, portMAX_DELAY);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

// Tarea 2: Control de Setpoint
void vTaskSetpoint(void *pvParameters) {
    SemaphoreHandle_t semphr;
    semphr = xSemaphoreCreateCounting (100, 50);
    while(1){
        if(GPIO_PinRead(S1)){
            xSemaphoreGive(semphr);
        }
        if(GPIO_PinRead(S2)) {
            xSemaphoreTake(semphr, portMAX_DELAY);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// Tarea 3: Recepción de datos de la cola
void task_display(void *params) {
    data_t recibido;
    while(1) {
        if(xQueueReceive(queue, &recibido, portMAX_DELAY) == pdPASS) {
            PRINTF("Task Display -> Lux: %d, Setpoint: %d, Brillo: %d\r\n", 
                   recibido.lux, recibido.setpoint, recibido.brillo_led);
        }
    }
}

// --- Funcion Principal ---
int main(void) {
    BOARD_InitBootPins();
    BOARD_InitBootClocks();
    BOARD_InitDebugConsole();
    BOARD_InitPeripherals();

    // Crear la cola para 10 elementos tipo data_t
    queue = xQueueCreate(10, sizeof(data_t));
    if(queue == NULL) {
        PRINTF("Error creando la cola\r\n");
        while(1);
    }

    // Configuración del PWM (LEDs) e I2C (BH1750)
    CLOCK_EnableClock(kCLOCK_Swm);
    SWM_SetMovablePinSelect(SWM0, kSWM_SCT_OUT4, kSWM_PortPin_P1_1); //LED AZUL
    SWM_SetMovablePinSelect(SWM0, kSWM_SCT_OUT3, kSWM_PortPin_P1_2); //LED ROJO
    CLOCK_DisableClock(kCLOCK_Swm);

    uint32_t sctimer_clock = CLOCK_GetFreq(kCLOCK_Fro);
    sctimer_config_t sctimer_config;
    SCTIMER_GetDefaultConfig(&sctimer_config);
    SCTIMER_Init(SCT0, &sctimer_config);

    sctimer_pwm_signal_param_t pwm_config = {kSCTIMER_Out_4, kSCTIMER_LowTrue, 100};
    uint32_t led_azul;
    SCTIMER_SetupPwm(SCT0,&pwm_config,kSCTIMER_CenterAlignedPwm,10000,sctimer_clock,&led_azul);

    sctimer_pwm_signal_param_t pwm_config2 = {kSCTIMER_Out_3, kSCTIMER_LowTrue, 100};
    uint32_t led_rojo;
    SCTIMER_SetupPwm(SCT0,&pwm_config2,kSCTIMER_CenterAlignedPwm,10000,sctimer_clock,&led_rojo);

    CLOCK_Select(kI2C1_Clk_From_MainClk);
    CLOCK_EnableClock(kCLOCK_Swm);
    SWM_SetMovablePinSelect(SWM0, kSWM_I2C1_SDA, kSWM_PortPin_P0_27);
    SWM_SetMovablePinSelect(SWM0, kSWM_I2C1_SCL, kSWM_PortPin_P0_26);
    CLOCK_DisableClock(kCLOCK_Swm);

    i2c_master_config_t config;
    I2C_MasterGetDefaultConfig(&config);
    config.baudRate_Bps = 400000;
    I2C_MasterInit(I2C1, &config, SystemCoreClock);

    if(I2C_MasterStart(I2C1, BH1750_ADDR, kI2C_Write) == kStatus_Success) {
        uint8_t cmd = 0x01;
        I2C_MasterWriteBlocking(I2C1, &cmd, 1, kI2C_TransferDefaultFlag);
        I2C_MasterStop(I2C1);
    }
    if(I2C_MasterStart(I2C1, BH1750_ADDR, kI2C_Write) == kStatus_Success) {
        uint8_t cmd = 0x10;
        I2C_MasterWriteBlocking(I2C1, &cmd, 1, kI2C_TransferDefaultFlag);
        I2C_MasterStop(I2C1);
    }

    // Crear tareas
    xTaskCreate(task_sensor, "Lux", configMINIMAL_STACK_SIZE + 100, NULL, 3, NULL);
    xTaskCreate(vTaskSetpoint, "Setpoint", configMINIMAL_STACK_SIZE + 100, NULL, 2, NULL);
    xTaskCreate(task_display, "Display", configMINIMAL_STACK_SIZE + 100, NULL, 1, NULL);

    // Iniciar scheduler
    vTaskStartScheduler();

    while(1) { }
}