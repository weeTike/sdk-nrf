/*
 * Copyright (c) 2026 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: LicenseRef-Nordic-5-Clause
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <dk_buttons_and_leds.h>
#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/decision.h>
#include <zephyr/bluetooth/gap.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(dbaf_advertiser, LOG_LEVEL_INF);

#define COMPANY_ID_NORDIC 0x0059U

#define STATE_NORMAL 0x00U
#define STATE_ALARM  0x01U

#define STATE_LED     DK_LED1
#define STATE_BTN_MSK DK_BTN1_MSK

#define RPA_LOG_DELAY K_MSEC(100)

static uint8_t demo_key[BT_LE_DECISION_KEY_SIZE];
static struct bt_le_ext_adv *adv_set;
static uint8_t current_state = STATE_NORMAL;
static bool leds_ready;

static void state_update_work_handler(struct k_work *work);
static void rpa_log_work_handler(struct k_work *work);

static K_WORK_DEFINE(state_update_work, state_update_work_handler);
static K_WORK_DELAYABLE_DEFINE(rpa_log_work, rpa_log_work_handler);

static const char *state_name(uint8_t state)
{
	return (state == STATE_ALARM) ? "alarm" : "normal";
}

static int parse_demo_key(uint8_t out[BT_LE_DECISION_KEY_SIZE])
{
	const char *hex = CONFIG_SAMPLE_DBAF_KEY;
	size_t hex_len = strlen(hex);

	if (hex_len != BT_LE_DECISION_KEY_SIZE * 2U) {
		return -EINVAL;
	}

	if (hex2bin(hex, hex_len, out, BT_LE_DECISION_KEY_SIZE) != BT_LE_DECISION_KEY_SIZE) {
		return -EINVAL;
	}

	return 0;
}

static void log_adv_addr(const char *label)
{
	struct bt_le_ext_adv_info info;
	char addr_str[BT_ADDR_LE_STR_LEN];
	int err;

	err = bt_le_ext_adv_get_info(adv_set, &info);
	if (err != 0) {
		LOG_ERR("Failed to read advertising set info (err %d)", err);
		return;
	}

	bt_addr_le_to_str(info.addr, addr_str, sizeof(addr_str));
	LOG_INF("%s: %s", label, addr_str);
}

static int apply_state(uint8_t state)
{
	const struct bt_le_decision_data decision = {
		.key = demo_key,
		.data = &state,
		.data_len = sizeof(state),
	};
	/* Mirror the state octet in AUX_ADV_IND so scanners can display it,
	 * because HCI Extended Advertising Reports carry AUX_ADV_IND data
	 * rather than the primary decision PDU payload.
	 */
	const uint8_t mfg_data[] = {
		BT_BYTES_LIST_LE16(COMPANY_ID_NORDIC),
		state,
	};
	const struct bt_data ad[] = {
		BT_DATA(BT_DATA_MANUFACTURER_DATA, mfg_data, sizeof(mfg_data)),
	};
	int err;

	err = bt_le_ext_adv_set_decision_data(adv_set, &decision);
	if (err != 0) {
		LOG_ERR("Failed to set decision data (err %d)", err);
		return err;
	}

	err = bt_le_ext_adv_set_data(adv_set, ad, ARRAY_SIZE(ad), NULL, 0);
	if (err != 0) {
		LOG_ERR("Failed to set advertising data (err %d)", err);
		return err;
	}

	if (leds_ready) {
		dk_set_led(STATE_LED, (state == STATE_ALARM) ? 1U : 0U);
	}

	LOG_INF("State set to %s (0x%02x)", state_name(state), state);

	return 0;
}

static void state_update_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	uint8_t next_state = (current_state == STATE_NORMAL) ? STATE_ALARM : STATE_NORMAL;

	if (apply_state(next_state) == 0) {
		current_state = next_state;
	}
}

static void rpa_log_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	log_adv_addr("RPA rotated");
}

static bool adv_rpa_expired_cb(struct bt_le_ext_adv *adv)
{
	ARG_UNUSED(adv);

	/* Wait until the host has updated the address after expiring before logging it. */
	k_work_reschedule(&rpa_log_work, RPA_LOG_DELAY);

	return true;
}

static const struct bt_le_ext_adv_cb adv_cb = {
	.rpa_expired = adv_rpa_expired_cb,
};

static void button_changed(uint32_t button_state, uint32_t has_changed)
{
	if ((button_state & has_changed & STATE_BTN_MSK) != 0U) {
		k_work_submit(&state_update_work);
	}
}

int main(void)
{
	const struct bt_le_adv_param adv_param = BT_LE_ADV_PARAM_INIT(
		BT_LE_ADV_OPT_EXT_ADV | BT_LE_ADV_OPT_DECISION_PDUS,
		BT_GAP_ADV_FAST_INT_MIN_2,
		BT_GAP_ADV_FAST_INT_MAX_2,
		NULL);
	int err;

	LOG_INF("Starting Bluetooth Decision-Based Advertising Filtering advertiser sample");

	err = parse_demo_key(demo_key);
	if (err != 0) {
		LOG_ERR("Invalid CONFIG_SAMPLE_DBAF_KEY (must be 32 hex chars)");
		return 0;
	}

	err = dk_leds_init();
	if (err != 0) {
		LOG_WRN("LEDs init failed (err %d); continuing without LEDs", err);
	} else {
		leds_ready = true;
	}

	err = dk_buttons_init(button_changed);
	if (err != 0) {
		LOG_WRN("Buttons init failed (err %d); continuing without buttons", err);
	}

	err = bt_enable(NULL);
	if (err != 0) {
		LOG_ERR("Bluetooth init failed (err %d)", err);
		return 0;
	}

	LOG_INF("Bluetooth initialized");

	err = bt_le_ext_adv_create(&adv_param, &adv_cb, &adv_set);
	if (err != 0) {
		LOG_ERR("Failed to create advertising set (err %d)", err);
		return 0;
	}

	err = apply_state(current_state);
	if (err != 0) {
		return 0;
	}

	err = bt_le_ext_adv_start(adv_set, BT_LE_EXT_ADV_START_DEFAULT);
	if (err != 0) {
		LOG_ERR("Failed to start advertising (err %d)", err);
		return 0;
	}

	log_adv_addr("Advertising started with RPA");
	LOG_INF("Button 0: toggle state (normal / alarm)");

	return 0;
}
