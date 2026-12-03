/*
 * Copyright (c) 2026 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: LicenseRef-Nordic-5-Clause
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <dk_buttons_and_leds.h>
#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/decision.h>
#include <zephyr/bluetooth/gap.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(dbaf_scanner, LOG_LEVEL_INF);

#define COMPANY_ID_NORDIC 0x0059U

#define STATE_NORMAL 0x00U
#define STATE_ALARM  0x01U

#define NEARBY_RSSI_MAX 20

#define FILTER_BTN_MSK DK_BTN1_MSK
#define MODE_BTN_MSK   DK_BTN2_MSK

#define LED_DBAF_MODE    DK_LED1
#define LED_NORMAL_ADV   DK_LED2
#define LED_FILTER_ALARM DK_LED3
#define LED_FILTER_OR    DK_LED4

#define RATE_REPORT_PERIOD K_SECONDS(1)
#define MAX_TRACKED_ADV    16U

enum filter_mode {
	FILTER_ANY_DEVICE = 0,
	FILTER_ALARM,
	FILTER_ALARM_OR_NEARBY,
	FILTER_COUNT,
};

enum scan_mode {
	SCAN_MODE_DBAF_ONLY = 0,
	SCAN_MODE_DBAF_AND_NORMAL,
	SCAN_MODE_DBAF_OFF,
	SCAN_MODE_COUNT,
};

struct adv_state_ctx {
	bool found;
	uint8_t state;
};

struct adv_stats {
	bt_addr_le_t addr;
	uint32_t count;
	int32_t rssi_sum;
	uint32_t rssi_count;
	bool has_state;
	uint8_t state;
};

static uint8_t demo_key[BT_LE_DECISION_KEY_SIZE];
static enum filter_mode active_filter = FILTER_ANY_DEVICE;
static enum scan_mode active_mode = SCAN_MODE_DBAF_ONLY;
static bool leds_ready;

static struct k_spinlock stats_lock;
static struct adv_stats adv_table[MAX_TRACKED_ADV];
static size_t adv_table_len;
static uint32_t total_reports;
static uint32_t overflow_packets;

static void filter_cycle_work_handler(struct k_work *work);
static void mode_cycle_work_handler(struct k_work *work);
static void rate_report_work_handler(struct k_work *work);

static K_WORK_DEFINE(filter_cycle_work, filter_cycle_work_handler);
static K_WORK_DEFINE(mode_cycle_work, mode_cycle_work_handler);
static K_WORK_DELAYABLE_DEFINE(rate_report_work, rate_report_work_handler);

static bool scan_mode_uses_dbaf(enum scan_mode mode)
{
	return mode != SCAN_MODE_DBAF_OFF;
}

static bool scan_mode_uses_normal(enum scan_mode mode)
{
	return mode != SCAN_MODE_DBAF_ONLY;
}

static const char *filter_name(enum filter_mode mode)
{
	switch (mode) {
	case FILTER_ANY_DEVICE:
		return "any of my devices";
	case FILTER_ALARM:
		return "state = alarm";
	case FILTER_ALARM_OR_NEARBY:
		return "alarm OR nearby";
	default:
		return "unknown";
	}
}

static const char *scan_mode_name(enum scan_mode mode)
{
	switch (mode) {
	case SCAN_MODE_DBAF_ONLY:
		return "DBAF only";
	case SCAN_MODE_DBAF_AND_NORMAL:
		return "DBAF + normal";
	case SCAN_MODE_DBAF_OFF:
		return "DBAF off";
	default:
		return "unknown";
	}
}

static uint32_t scan_mode_options(enum scan_mode mode)
{
	switch (mode) {
	case SCAN_MODE_DBAF_ONLY:
		return BT_LE_SCAN_OPT_DECISIONS_ONLY;
	case SCAN_MODE_DBAF_AND_NORMAL:
		return BT_LE_SCAN_OPT_DECISIONS;
	case SCAN_MODE_DBAF_OFF:
	default:
		return BT_LE_SCAN_OPT_NONE;
	}
}

static const char *state_name(uint8_t state)
{
	switch (state) {
	case STATE_NORMAL:
		return "normal";
	case STATE_ALARM:
		return "alarm ";
	default:
		return "unknown";
	}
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

static void update_leds(void)
{
	bool dbaf_on;
	bool normal_on;

	if (!leds_ready) {
		return;
	}

	dbaf_on = scan_mode_uses_dbaf(active_mode);
	normal_on = scan_mode_uses_normal(active_mode);

	dk_set_led(LED_DBAF_MODE, dbaf_on ? 1U : 0U);
	dk_set_led(LED_NORMAL_ADV, normal_on ? 1U : 0U);
	dk_set_led(LED_FILTER_ALARM, (dbaf_on && active_filter == FILTER_ALARM) ? 1U : 0U);
	dk_set_led(LED_FILTER_OR, (dbaf_on && active_filter == FILTER_ALARM_OR_NEARBY) ? 1U : 0U);
}

static int apply_decision_instructions(enum filter_mode mode)
{
	int err;

	switch (mode) {
	case FILTER_ANY_DEVICE: {
		const struct bt_le_decision_test tests[] = {
			BT_LE_DECISION_TEST_TAG(demo_key),
		};
		const struct bt_le_decision_group groups[] = {
			BT_LE_DECISION_GROUP(tests),
		};

		err = bt_le_scan_set_decision_instructions(groups, ARRAY_SIZE(groups));
		break;
	}
	case FILTER_ALARM: {
		const struct bt_le_decision_test tests[] = {
			BT_LE_DECISION_TEST_TAG(demo_key),
			BT_LE_DECISION_TEST_DATA_EQUALS(STATE_ALARM),
		};
		const struct bt_le_decision_group groups[] = {
			BT_LE_DECISION_GROUP(tests),
		};

		err = bt_le_scan_set_decision_instructions(groups, ARRAY_SIZE(groups));
		break;
	}
	case FILTER_ALARM_OR_NEARBY: {
		const struct bt_le_decision_test alarm_tests[] = {
			BT_LE_DECISION_TEST_TAG(demo_key),
			BT_LE_DECISION_TEST_DATA_EQUALS(STATE_ALARM),
		};
		const struct bt_le_decision_test nearby_tests[] = {
			BT_LE_DECISION_TEST_TAG(demo_key),
			BT_LE_DECISION_TEST_RSSI(CONFIG_SAMPLE_DBAF_NEARBY_RSSI_MIN,
						 NEARBY_RSSI_MAX),
		};
		const struct bt_le_decision_group groups[] = {
			BT_LE_DECISION_GROUP(alarm_tests),
			BT_LE_DECISION_GROUP(nearby_tests),
		};

		err = bt_le_scan_set_decision_instructions(groups, ARRAY_SIZE(groups));
		break;
	}
	default:
		return -EINVAL;
	}

	if (err != 0) {
		LOG_ERR("Failed to set decision instructions (err %d)", err);
		return err;
	}

	LOG_INF("Decision instructions set to: %s", filter_name(mode));

	return 0;
}

static int start_scanning(enum scan_mode mode)
{
	const struct bt_le_scan_param scan_param = {
		.type = BT_LE_SCAN_TYPE_PASSIVE,
		.options = scan_mode_options(mode),
		.interval = BT_GAP_SCAN_FAST_INTERVAL,
		.window = BT_GAP_SCAN_FAST_WINDOW,
	};
	int err;

	err = bt_le_scan_start(&scan_param, NULL);
	if (err != 0) {
		LOG_ERR("Failed to start scanning (err %d)", err);
		return err;
	}

	if (scan_mode_uses_dbaf(mode)) {
		LOG_INF("Scanning started (%s, filter: %s)",
			scan_mode_name(mode), filter_name(active_filter));
	} else {
		LOG_INF("Scanning started (%s)", scan_mode_name(mode));
	}

	return 0;
}

static bool parse_mfg_data_cb(struct bt_data *data, void *user_data)
{
	struct adv_state_ctx *ctx = user_data;

	if (data->type == BT_DATA_MANUFACTURER_DATA && data->data_len == 3U &&
	    sys_get_le16(data->data) == COMPANY_ID_NORDIC) {
		ctx->state = data->data[2];
		ctx->found = true;
		return false;
	}

	return true;
}

static void init_adv_entry(struct adv_stats *entry, const struct bt_le_scan_recv_info *info,
			   const struct adv_state_ctx *state_ctx)
{
	bt_addr_le_copy(&entry->addr, info->addr);
	entry->count = 1U;
	entry->rssi_sum = (info->rssi != BT_GAP_RSSI_INVALID) ? info->rssi : 0;
	entry->rssi_count = (info->rssi != BT_GAP_RSSI_INVALID) ? 1U : 0U;
	entry->has_state = state_ctx->found;
	entry->state = state_ctx->state;
}

static void scan_recv(const struct bt_le_scan_recv_info *info, struct net_buf_simple *buf)
{
	struct adv_state_ctx state_ctx = {0};
	k_spinlock_key_t key;
	struct adv_stats *entry = NULL;

	bt_data_parse(buf, parse_mfg_data_cb, &state_ctx);

	key = k_spin_lock(&stats_lock);

	total_reports++;

	/* Count normal advertisers in Reports per second only; track
	 * per-advertiser summaries only for DBAF advertisers.
	 */
	if (active_mode == SCAN_MODE_DBAF_OFF ||
	    (active_mode == SCAN_MODE_DBAF_AND_NORMAL && !state_ctx.found)) {
		k_spin_unlock(&stats_lock, key);
		return;
	}

	for (size_t i = 0; i < adv_table_len; i++) {
		if (bt_addr_le_eq(&adv_table[i].addr, info->addr)) {
			entry = &adv_table[i];
			break;
		}
	}

	if (entry != NULL) {
		entry->count++;
		if (info->rssi != BT_GAP_RSSI_INVALID) {
			entry->rssi_sum += info->rssi;
			entry->rssi_count++;
		}
		if (state_ctx.found) {
			entry->has_state = true;
			entry->state = state_ctx.state;
		}
	} else if (adv_table_len < MAX_TRACKED_ADV) {
		init_adv_entry(&adv_table[adv_table_len++], info, &state_ctx);
	} else {
		overflow_packets++;
	}

	k_spin_unlock(&stats_lock, key);
}

static struct bt_le_scan_cb scan_callbacks = {
	.recv = scan_recv,
};

static void filter_cycle_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	enum filter_mode next_filter = (active_filter + 1) % FILTER_COUNT;

	if (apply_decision_instructions(next_filter) == 0) {
		active_filter = next_filter;
		update_leds();
	}
}

static void mode_cycle_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	enum scan_mode prev_mode = active_mode;
	enum scan_mode next_mode = (active_mode + 1) % SCAN_MODE_COUNT;
	k_spinlock_key_t key;
	int err;

	err = bt_le_scan_stop();
	if (err != 0) {
		LOG_ERR("Failed to stop scanning (err %d)", err);
		return;
	}

	key = k_spin_lock(&stats_lock);
	active_mode = next_mode;
	adv_table_len = 0U;
	total_reports = 0U;
	overflow_packets = 0U;
	k_spin_unlock(&stats_lock, key);

	err = start_scanning(next_mode);
	if (err != 0) {
		key = k_spin_lock(&stats_lock);
		active_mode = prev_mode;
		k_spin_unlock(&stats_lock, key);
		(void)start_scanning(prev_mode);
	}

	update_leds();
}

static int32_t adv_avg_rssi(const struct adv_stats *entry)
{
	int32_t half = (int32_t)(entry->rssi_count / 2U);

	if (entry->rssi_sum >= 0) {
		return (entry->rssi_sum + half) / (int32_t)entry->rssi_count;
	}

	return (entry->rssi_sum - half) / (int32_t)entry->rssi_count;
}

static int compare_adv_addr(const void *a, const void *b)
{
	const struct adv_stats *ea = a;
	const struct adv_stats *eb = b;

	return bt_addr_le_cmp(&ea->addr, &eb->addr);
}

static void log_adv_entry(const struct adv_stats *entry)
{
	char addr_str[BT_ADDR_LE_STR_LEN];
	const char *pkt_word = (entry->count == 1U) ? "packet" : "packets";

	bt_addr_le_to_str(&entry->addr, addr_str, sizeof(addr_str));

	if (entry->rssi_count > 0U) {
		int32_t avg_rssi = adv_avg_rssi(entry);

		if (entry->has_state) {
			LOG_INF("  DBAF adv: %s: %u %s, avg RSSI %d dBm, state %s (0x%02x)",
				addr_str, entry->count, pkt_word, avg_rssi,
				state_name(entry->state), entry->state);
		} else {
			LOG_INF("  %s: %u %s, avg RSSI %d dBm",
				addr_str, entry->count, pkt_word, avg_rssi);
		}
	} else if (entry->has_state) {
		LOG_INF("  %s: %u %s, avg RSSI N/A, state %s (0x%02x)",
			addr_str, entry->count, pkt_word,
			state_name(entry->state), entry->state);
	} else {
		LOG_INF("  %s: %u %s, avg RSSI N/A", addr_str, entry->count, pkt_word);
	}
}

static void rate_report_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	struct adv_stats snapshot[MAX_TRACKED_ADV];
	size_t snapshot_len;
	uint32_t total;
	uint32_t extra_packets;
	enum scan_mode mode;
	k_spinlock_key_t key;

	key = k_spin_lock(&stats_lock);
	snapshot_len = adv_table_len;
	if (snapshot_len > 0U) {
		memcpy(snapshot, adv_table, snapshot_len * sizeof(snapshot[0]));
	}
	total = total_reports;
	extra_packets = overflow_packets;
	mode = active_mode;
	adv_table_len = 0U;
	total_reports = 0U;
	overflow_packets = 0U;
	k_spin_unlock(&stats_lock, key);

	qsort(snapshot, snapshot_len, sizeof(snapshot[0]), compare_adv_addr);

	if (scan_mode_uses_dbaf(mode)) {
		LOG_INF("Reports per second: %u (%s, filter: %s)",
			total, scan_mode_name(mode), filter_name(active_filter));
	} else {
		LOG_INF("Reports per second: %u (%s)", total, scan_mode_name(mode));
	}

	for (size_t i = 0; i < snapshot_len; i++) {
		log_adv_entry(&snapshot[i]);
	}

	if (extra_packets > 0U) {
		LOG_INF("  ... and %u %s from other DBAF advertisers",
			extra_packets, (extra_packets == 1U) ? "packet" : "packets");
	}

	k_work_reschedule(&rate_report_work, RATE_REPORT_PERIOD);
}

static void button_changed(uint32_t button_state, uint32_t has_changed)
{
	uint32_t pressed = button_state & has_changed;

	if ((pressed & FILTER_BTN_MSK) != 0U) {
		k_work_submit(&filter_cycle_work);
	}

	if ((pressed & MODE_BTN_MSK) != 0U) {
		k_work_submit(&mode_cycle_work);
	}
}

int main(void)
{
	int err;

	LOG_INF("Starting Bluetooth Decision-Based Advertising Filtering scanner sample");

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

	bt_le_scan_cb_register(&scan_callbacks);

	err = apply_decision_instructions(active_filter);
	if (err != 0) {
		return 0;
	}

	err = start_scanning(active_mode);
	if (err != 0) {
		return 0;
	}

	update_leds();
	LOG_INF("Button 0: cycle DBAF filter (any of my devices / state = alarm / alarm OR nearby)");
	LOG_INF("Button 1: cycle scan mode (DBAF only / DBAF + normal / DBAF off)");
	k_work_reschedule(&rate_report_work, RATE_REPORT_PERIOD);

	return 0;
}
