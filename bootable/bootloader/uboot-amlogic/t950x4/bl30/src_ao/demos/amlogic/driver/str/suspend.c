// SPDX-License-Identifier: (GPL-2.0+ OR MIT)



#include "FreeRTOS.h" /* Must come first. */
#include "task.h"     /* RTOS task related API prototypes. */
#include "queue.h"    /* RTOS queue related API prototypes. */
#include "timers.h"   /* Software timer related API prototypes. */
#include "semphr.h"   /* Semaphore related API prototypes. */
#include "myprintf.h"

#include <unistd.h>

#include "n200_func.h"
#include "common.h"
#include "riscv_encoding.h"
#include "suspend.h"
#include "power.h"

#include "hdmi_cec.h"
#include "vrtc.h"
#include "mailbox-api.h"
#include "wakeup.h"
#include "gpio.h"

void system_resume(uint32_t pm);
void system_suspend(uint32_t pm);
void set_reason_flag(char exit_reason);
void create_str_task(void);
uint32_t get_reason_flag(void);
void *xMboxGetWakeupReason(void *msg);
void *xMboxClrWakeupReason(void *msg);
void set_suspend_flag(void);
#ifdef SHINE_PROJECT
extern vGetBoardID(void);
#endif

SemaphoreHandle_t xSTRSemaphore = NULL;
QueueHandle_t xSTRQueue = NULL;
SemaphoreHandle_t xSTRFlagSem = NULL;
uint32_t suspend_flag;
uint32_t power_mode;

WakeUp_Reason vWakeupReason[] = {
	[UDEFINED_WAKEUP] = { .name = "undefine" },
	[REMOTE_CUS5_WAKEUP] = { .name = "presetting1" },
	[REMOTE_WAKEUP] = { .name = "remote" },
	[RTC_WAKEUP] = { .name = "rtc" },
	[BT_WAKEUP] = { .name = "bt" },
	[WIFI_WAKEUP] = { .name = "wifi" },
	[POWER_KEY_WAKEUP] = { .name = "powerkey" },
	[AUTO_WAKEUP] = { .name = "auto" },
	[CEC_WAKEUP] = { .name = "cec" },
	[REMOTE_CUS_WAKEUP] = { .name = "hulu" },
	[ETH_PMT_WAKEUP] = { .name = "eth" },
	[REMOTE_CUS6_WAKEUP] = { .name = "presetting2" },
	[REMOTE_CUS1_WAKEUP] = { .name = "netflix" },
	[REMOTE_CUS2_WAKEUP] = { .name = "prime video" },
	[REMOTE_CUS3_WAKEUP] = { .name = "disney" },
};

void set_suspend_flag(void)
{
	taskENTER_CRITICAL();
	suspend_flag = 1;
	taskEXIT_CRITICAL();
	EnableIrq(73); //add eth debug
}

void vCEC_task(void *pvParameters)
{
	u32 ret;
	u32 buf[4] = {0};

	buf[0] = CEC_WAKEUP;

	pvParameters = pvParameters;
	ret = cec_init_config();
	if (!ret) {
		printf("cec not enable\n");
		goto idle;
	}
	cec_delay(100);
	while (1) {
		//printf("%s 01\n", __func__);
		vTaskDelay(pdMS_TO_TICKS(20));
		cec_suspend_handle();
		if (cec_get_wakup_flag()) {
			STR_Wakeup_src_Queue_Send(buf);
			break;
		}
	}

idle:
	for ( ;; ) {
		vTaskDelay(pdMS_TO_TICKS(2000));
		//printf("%s idle\n", __func__);
	}
}

__attribute__((weak)) void vDDR_suspend(uint32_t st_f)
{
	st_f = st_f;
}

__attribute__((weak)) void vDDR_resume(uint32_t st_f)
{
	st_f = st_f;
}

#ifdef SHINE_PROJECT
extern int led_flag;
#endif

void system_resume(uint32_t pm)
{
	uint32_t shutdown_flag = 0;

	if (pm == 0xf)
	{
		shutdown_flag = 1;
		printf("LED:ON\n");
#ifdef SHINE_PROJECT
		if (led_flag == 2) {
			xLedsStateSetBreath(1,4);
		} else {
			xLedsStateSetBreath(0,4);
		}
#else
		xLedsStateSetBreath(0,4);
#endif
	}
	else
	{
#if defined(SHINE_PROJECT) || defined(HADRIAN_PROJECT)
/*RTC wake up will not really wake up device, so no need LED off*/
		if (((REG32(WAKEUP_REASON_STICK_REG)) & 0xf) == RTC_WAKEUP) {
			printf("RTC_WAKEUP no need LED:OFF\n");
		} else {
			printf("LED:OFF\n");
			xLedsStateSetBrightness(0, 0);
		}
#else
		printf("LED:OFF\n");
		xLedsStateSetBrightness(0, 0);
#endif
	}

	/*Need clr alarm ASAP*/
	alarm_clr();
	str_power_on(shutdown_flag);
	vDDR_resume(shutdown_flag);
	str_hw_disable();
	vRTC_update();
	wakeup_ap();
	clear_wakeup_trigger();
	/*Shutdown*/
	if (shutdown_flag)
		watchdog_reset_system();
}
#ifdef SHINE_PROJECT
extern int led_brightness;
extern int poweroff_gpioh7;
#endif
void system_suspend(uint32_t pm)
{
	uint32_t shutdown_flag = 0;
#ifdef HADRIAN_PROJECT
        int ret;
        ret = xGpioSetDir(GPIOH_7,GPIO_DIR_OUT);
        if (ret < 0) {
                printf("GPIOH_7 set gpio dir fail\n");
            	return;
        }

        ret = xGpioSetValue(GPIOH_7,GPIO_LEVEL_LOW);
        if (ret < 0) {
                printf("GPIOH_7 set gpio val fail\n");
                return;
        }
#endif
#ifdef SHINE_PROJECT
/*used for workaround HADRIAN MARIBRONZE I2C issue*/
	if(poweroff_gpioh7){
		int ret;
        	ret = xGpioSetDir(GPIOH_7,GPIO_DIR_OUT);
        	if (ret < 0) {
                	printf("GPIOH_7 set gpio dir fail\n");
                	return;
        	}

        	ret = xGpioSetValue(GPIOH_7,GPIO_LEVEL_LOW);
        	if (ret < 0) {
                	printf("GPIOH_7 set gpio val fail\n");
                	return;
        	}
	}
#endif
	if (pm == 0xf)
		shutdown_flag = 1;

	/*Need set alarm ASAP*/
	alarm_set();
	str_hw_init();
	/*Set flag befor delay. It can be wakeup during delay*/
	set_suspend_flag();
	/*Delay 500ms for FSM switch to off*/
	vTaskDelay(pdMS_TO_TICKS(500));
	vDDR_suspend(shutdown_flag);
	str_power_off(shutdown_flag);
#ifdef HADRIAN_PROJECT
	printf("hadrian suspend don't control led\n");
#elif  SHINE_PROJECT
	int board_id = vGetBoardID();
	printf("LED:Brightness %d%%\n", led_brightness);
	printf("LED:led_flag %d%%\n", led_flag);
	if (led_flag == 2) {
		xLedsStateSetBrightness(1, led_brightness*255/100);
		xLedsStateSetBrightness(0, 0);
	} else if (5 == board_id) {
		printf("maribronze suspend don't control led\n");
	} else {
		printf("others shine project\n");
		xLedsStateSetBrightness(0, led_brightness*255/100);
	}
#else
	printf("LED:Brightness 20%%\n");
	xLedsStateSetBrightness(0, 51);
#endif
}

void set_reason_flag(char exit_reason)
{
	REG32(WAKEUP_REASON_STICK_REG) &= ~0xf;
	REG32(WAKEUP_REASON_STICK_REG) |= exit_reason;
}

uint32_t get_reason_flag(void)
{
	return REG32(WAKEUP_REASON_STICK_REG) & 0xf;
}

void *xMboxGetWakeupReason(void *msg)
{
	*(uint32_t *)msg = get_reason_flag();
	return NULL;
}

void *xMboxClrWakeupReason(void *msg)
{
	msg = msg;
	return NULL;
}

void STR_Start_Sem_Give_FromISR(void)
{
	BaseType_t xHigherPriorityTaskWoken;
	xSemaphoreGiveFromISR(xSTRSemaphore, &xHigherPriorityTaskWoken);
}

void STR_Start_Sem_Give(void)
{
	xSemaphoreGive(xSTRSemaphore);
}


void STR_Wakeup_src_Queue_Send_FromISR(uint32_t *src)
{
	BaseType_t xHigherPriorityTaskWoken;
	uint32_t flag = 0;
	UBaseType_t uxSavedInterruptStatus;

	uxSavedInterruptStatus = taskENTER_CRITICAL_FROM_ISR();
	if (suspend_flag) {
		suspend_flag = 0;
		flag = 1;
	}
	taskEXIT_CRITICAL_FROM_ISR(uxSavedInterruptStatus);

	if (flag)
		xQueueSendFromISR(xSTRQueue, src, &xHigherPriorityTaskWoken);
}

void STR_Wakeup_src_Queue_Send(uint32_t *src)
{
	uint32_t flag = 0;

	taskENTER_CRITICAL();
	if (suspend_flag) {
		suspend_flag = 0;
		flag = 1;
	}
	taskEXIT_CRITICAL();

	if (flag)
		xQueueSend(xSTRQueue, src, portMAX_DELAY);
}

void *xMboxSuspend_Sem(void *msg)
{
	power_mode = *(uint32_t *)msg;

	printf("power_mode=0x%x\n",power_mode);
	STR_Start_Sem_Give();
	return NULL;
}

static void vSTRTask( void *pvParameters )
{
	/*make compiler happy*/
	uint32_t buffer = UDEFINED_WAKEUP;
	uint32_t exit_reason = 0;

	pvParameters = pvParameters;
	xSTRQueue = xQueueCreate(STR_QUEUE_LENGTH, STR_QUEUE_ITEM_SIZE);
	configASSERT(xSTRQueue);
	xSTRSemaphore = xSemaphoreCreateBinary();
	configASSERT(xSTRSemaphore);

	while (1) {
		xSemaphoreTake(xSTRSemaphore, portMAX_DELAY);
		system_suspend(power_mode);
		while (xQueueReceive(xSTRQueue, &buffer, portMAX_DELAY))
		{
			switch (buffer)
			{
				case REMOTE_WAKEUP:
					exit_reason = REMOTE_WAKEUP;
					break;
				case RTC_WAKEUP:
					exit_reason = RTC_WAKEUP;
					break;
				case BT_WAKEUP:
					exit_reason = BT_WAKEUP;
					break;
				case CEC_WAKEUP:
					exit_reason = CEC_WAKEUP;
					break;
				case REMOTE_CUS_WAKEUP:
					exit_reason = REMOTE_CUS_WAKEUP;
					break;
				case POWER_KEY_WAKEUP:
					exit_reason = POWER_KEY_WAKEUP;
					break;
				case ETH_PMT_WAKEUP:
					exit_reason = ETH_PMT_WAKEUP;
					break;
				case WIFI_WAKEUP:
					exit_reason = WIFI_WAKEUP;
					break;
				case REMOTE_CUS1_WAKEUP:
					exit_reason = REMOTE_CUS1_WAKEUP;
					break;
				case REMOTE_CUS2_WAKEUP:
					exit_reason = REMOTE_CUS2_WAKEUP;
					break;
				case REMOTE_CUS3_WAKEUP:
					exit_reason = REMOTE_CUS3_WAKEUP;
					break;
				case REMOTE_CUS5_WAKEUP:
					exit_reason = REMOTE_CUS5_WAKEUP;
					break;
				case REMOTE_CUS6_WAKEUP:
					exit_reason = REMOTE_CUS6_WAKEUP;
					break;
				default:
					break;
			}
			if (exit_reason) {
				printf("exit_reason=%d, %s\n",exit_reason, vWakeupReason[exit_reason].name);
				set_reason_flag((char)exit_reason);
				exit_reason = 0;
				system_resume(power_mode);
				goto loop;
			}
		}
		loop: continue;
	}
}

void create_str_task(void)
{
	int ret;

	if (xTaskCreate( vSTRTask, "STR_task", configMINIMAL_STACK_SIZE, NULL, 3, NULL ) < 0)
		printf("STR_task create fail!!\n");

	vCreat_alarm_timer();

	ret = xInstallRemoteMessageCallbackFeedBack(AOTEE_CHANNEL, MBX_CMD_SUSPEND,
						xMboxSuspend_Sem, 0);
	if (ret == MBOX_CALL_MAX)
		printf("mbox cmd 0x%x register fail\n", MBX_CMD_SUSPEND);

	ret = xInstallRemoteMessageCallbackFeedBack(AOREE_CHANNEL, MBX_CMD_GET_WAKEUP_REASON,
					xMboxGetWakeupReason, 1);
	if (ret == MBOX_CALL_MAX)
		printf("mbox cmd 0x%x register fail\n", MBX_CMD_GET_WAKEUP_REASON);

	ret = xInstallRemoteMessageCallbackFeedBack(AOREE_CHANNEL, MBX_CMD_CLR_WAKEUP_REASON,
					xMboxClrWakeupReason, 0);
	if (ret == MBOX_CALL_MAX)
		printf("mbox cmd 0x%x register fail\n", MBX_CMD_CLR_WAKEUP_REASON);
#ifdef CONFIG_ETH_WAKEUP
	ret = xInstallRemoteMessageCallbackFeedBack(AOREE_CHANNEL, MBX_CMD_SET_WOL_POWER,
					xETHPowerEnable, 0);
	if (ret == MBOX_CALL_MAX)
		printf("mbox cmd 0x%x register fail\n", MBX_CMD_SET_WOL_POWER);

#if defined(SHINE_PROJECT) || defined(DAHLIA_PROJECT)
	ret = xInstallRemoteMessageCallbackFeedBack(AOREE_CHANNEL, MBX_CMD_SET_WOL_GPIO,
                                        xETHPowerGPIO, 0);
        if (ret == MBOX_CALL_MAX)
                printf("mbox cmd 0x%x register fail\n", MBX_CMD_SET_WOL_GPIO);
#endif
#endif
}
