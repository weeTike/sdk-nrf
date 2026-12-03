.. _bluetooth_decision_based_adv_filtering:

.. ncs-sample::
   :title: Bluetooth: Decision-Based Advertising Filtering

   The Decision-Based Advertising Filtering (DBAF) sample demonstrates how a Bluetooth® LE scanner filters extended advertisements on the primary channel before receiving the secondary payload.
   It consists of an Advertiser application and a Scanner application that share a demonstration key and a 1-octet state value.

   .. note::
      Decision-Based Advertising Filtering and this sample are :ref:`experimental <software_maturity>`.

Requirements
************

The sample supports the following development kit:

.. table-from-sample-yaml::

To run this sample, you need two development kits: one programmed with the :file:`advertiser` application and the other programmed with the :file:`scanner` application.
A serial terminal connection to each development kit is required to observe the logs.

Overview
********

With Decision-Based Advertising Filtering, an advertiser begins each advertising event with a decision PDU (``ADV_DECISION_IND``) on the primary channel instead of a standard extended advertising header.
A scanner that enables decision filtering evaluates its decision instructions against the decision PDU in the controller and receives the secondary PDU (``AUX_ADV_IND``) only if a group of tests passes.
Non-matching decision PDUs and all standard advertisements are discarded by the controller without waking the host.

The sample demonstrates the following behaviors:

* **Resolvable Tag and privacy synchronization** - The advertiser enables Bluetooth LE privacy with a 30-second Resolvable Private Address (RPA) timeout (:kconfig:option:`CONFIG_BT_RPA_TIMEOUT`).
  Each time the RPA rotates, the host automatically generates a new Resolvable Tag from the shared key so the tag and address change together.
  The scanner continues accepting the advertiser across address rotations without interruption.
* **Decision data filtering** - The advertiser carries a 1-octet state (``normal`` = ``0x00``, ``alarm`` = ``0x01``) in its decision data.
  Because HCI Extended Advertising Reports deliver ``AUX_ADV_IND`` advertising data rather than the primary decision PDU payload, the advertiser also mirrors the state octet in ``AUX_ADV_IND`` Manufacturer Specific Data (Nordic company ID ``0x0059``) so the scanner can print the reported state.
* **AND / OR decision instructions** - The scanner cycles through three instruction sets:

  1. **Any of my devices** - One group testing the Resolvable Tag against the shared key.
  2. **State = alarm** - One group requiring both the Resolvable Tag and the 1-octet state to equal ``0x01`` (logical AND within a group).
  3. **Alarm OR nearby** - Two groups: one requiring the Resolvable Tag and state ``alarm``, and a second requiring the Resolvable Tag and RSSI at or above :option:`CONFIG_SAMPLE_DBAF_NEARBY_RSSI_MIN` (logical OR across groups).
* **Scan mode comparison and per-advertiser summary** - Every second, the scanner prints the total number of received reports per second followed by one summary line per matching DBAF advertiser (packet count, average RSSI, and state).
  Normal (non-decision) advertisers are counted in ``Reports per second`` without printing individual lines.
  You can cycle between three scan modes: **DBAF only** (``BT_LE_SCAN_OPT_DECISIONS_ONLY``), **DBAF + normal** (``BT_LE_SCAN_OPT_DECISIONS``), and **DBAF off** (``BT_LE_SCAN_OPT_NONE``).
  In an environment with many nearby Bluetooth LE advertisers, switching between these modes makes the difference between receiving only matching decision PDUs, receiving both decision and regular advertisements, and plain scanning immediately visible.

User interface
**************

Advertiser
==========

* **Button 0** (``DK_BTN1``) - Toggles the advertised state between ``normal`` (``0x00``) and ``alarm`` (``0x01``).
  Only the decision data and ``AUX_ADV_IND`` state change; the advertising address rotates independently on its 30-second RPA timeout.
* **LED 0** (``DK_LED1``) - Off when the state is ``normal``, lit when the state is ``alarm``.

Scanner
=======

* **Button 0** (``DK_BTN1``) - Cycles through the three DBAF instruction sets (``any of my devices``, ``state = alarm``, and ``alarm OR nearby``).
* **Button 1** (``DK_BTN2``) - Cycles through the three scan modes: ``DBAF only`` (``BT_LE_SCAN_OPT_DECISIONS_ONLY``), ``DBAF + normal`` (``BT_LE_SCAN_OPT_DECISIONS``), and ``DBAF off`` (``BT_LE_SCAN_OPT_NONE``).
* **LED 0** (``DK_LED1``) - Lit when DBAF filtering is enabled (``DBAF only`` or ``DBAF + normal``).
* **LED 1** (``DK_LED2``) - Lit when normal (non-decision) advertisements are also received (``DBAF + normal`` or ``DBAF off``).
* **LED 2** (``DK_LED3``) - Lit when DBAF is enabled and the active instruction set is ``state = alarm``.
* **LED 3** (``DK_LED4``) - Lit when DBAF is enabled and the active instruction set is ``alarm OR nearby``.

Configuration
*************

|config|

.. warning::
   :option:`CONFIG_SAMPLE_DBAF_KEY` is a fixed demonstration key compiled into both images so the sample works out of the box.
   It is not a key provisioning mechanism and must not be used in production products.

Configuration options
=====================

The following sample-specific options are defined in :file:`advertiser/Kconfig` and :file:`scanner/Kconfig` (:option:`CONFIG_SAMPLE_DBAF_KEY` is shared by both images and must match on both devices):

.. option:: CONFIG_SAMPLE_DBAF_KEY

   ``(string)`` Shared 128-bit DBAF Resolvable Tag demonstration key (32 hex chars).
   Default is ``"00112233445566778899aabbccddeeff"``.
   This key is compiled into both images for demonstration only and must not be used in production.

.. option:: CONFIG_SAMPLE_DBAF_NEARBY_RSSI_MIN

   ``(int)`` Minimum RSSI (dBm) for the scanner's nearby DBAF instruction group.
   Default is ``-55`` (valid range ``-127`` to ``20``).

Additional configuration
========================

Check and configure the following library and subsystem Kconfig options:

* :kconfig:option:`CONFIG_BT_BROADCASTER` - Enables the Bluetooth LE Broadcaster role (Advertiser).
* :kconfig:option:`CONFIG_BT_OBSERVER` - Enables the Bluetooth LE Observer role (Scanner).
* :kconfig:option:`CONFIG_BT_EXT_ADV` - Enables Extended Advertising and Scanning support.
* :kconfig:option:`CONFIG_BT_DECISION_BASED_ADV_FILTERING` - Enables Host DBAF support.
* :kconfig:option:`CONFIG_BT_CTLR_DECISION_BASED_ADV_FILTERING` - Enables SoftDevice Controller DBAF support.
* :kconfig:option:`CONFIG_BT_PRIVACY` - Enables Bluetooth LE privacy and RPA rotation (Advertiser).
* :kconfig:option:`CONFIG_BT_RPA_TIMEOUT` - Sets the RPA rotation interval in seconds (Advertiser, set to 30 seconds).
* :kconfig:option:`CONFIG_DK_LIBRARY` - Enables DK buttons and LEDs support.

Building and running
********************

.. |sample path| replace:: :file:`samples/bluetooth/decision_based_adv_filtering`

.. include:: /includes/build_and_run.txt

Build and program :file:`samples/bluetooth/decision_based_adv_filtering/advertiser` on one development kit and :file:`samples/bluetooth/decision_based_adv_filtering/scanner` on the second development kit.

Testing
=======

|test_sample|

1. Program one development kit with the :file:`advertiser` image and a second development kit with the :file:`scanner` image.
#. |connect_terminal_specific|
#. Reset both development kits.
#. Observe that the scanner starts in ``DBAF only`` mode (``any of my devices``) and prints a 1-second ``Reports per second`` summary with one line per advertiser (packet count, average RSSI, and state).
   Other nearby Bluetooth LE devices are not reported.
#. Wait 30 seconds and observe that the advertiser logs ``RPA rotated`` with a new address, while the scanner continues reporting packets under the new address without interruption.
#. Press **Button 0** on the scanner to switch to ``state = alarm``.
   Observe that ``Reports per second`` drops to ``0`` while the advertiser is in the ``normal`` state.
#. Press **Button 0** on the advertiser to switch to ``alarm`` (**LED 0** turns on).
   Observe that the scanner immediately resumes reporting the advertiser with ``state alarm (0x01)``.
#. Press **Button 0** on the advertiser again to return to ``normal``, then press **Button 0** on the scanner to select ``alarm OR nearby``.
   Move the two development kits closer together and farther apart to verify that reports appear when the RSSI is at or above :option:`CONFIG_SAMPLE_DBAF_NEARBY_RSSI_MIN` even in the ``normal`` state, and also appear at longer range when the advertiser switches to ``alarm``.
#. Press **Button 1** on the scanner to switch to ``DBAF + normal`` (**LED 0** and **LED 1** both lit).
   Observe that ``Reports per second`` increases to include both matching DBAF advertisers and nearby regular Bluetooth LE advertisers.
#. Press **Button 1** again to switch to ``DBAF off`` (**LED 1** lit, **LED 0** off).
   Observe that only regular Bluetooth LE advertisers are reported and decision PDUs are ignored.
   Press **Button 1** once more to return to ``DBAF only`` and observe the count drop back to only matching DBAF devices.

Sample output
=============

The following output is logged from the Advertiser:

.. code-block:: console

   [00:00:00.250,000] <inf> dbaf_advertiser: Starting Bluetooth Decision-Based Advertising Filtering advertiser sample
   ...
   [00:00:00.280,000] <inf> dbaf_advertiser: Bluetooth initialized
   [00:00:00.290,000] <inf> dbaf_advertiser: State set to normal (0x00)
   [00:00:00.300,000] <inf> dbaf_advertiser: Advertising started with RPA: R:4A:12:9C:80:3E:51
   [00:00:00.300,000] <inf> dbaf_advertiser: Button 0: toggle state (normal / alarm)
   [00:00:30.400,000] <inf> dbaf_advertiser: RPA rotated: R:6F:88:14:D2:71:A3
   [00:00:42.100,000] <inf> dbaf_advertiser: State set to alarm (0x01)
   [00:00:60.500,000] <inf> dbaf_advertiser: RPA rotated: R:4B:BD:D2:FA:C7:71

The following output is logged from the Scanner:

.. code-block:: console

   [00:00:00.250,000] <inf> dbaf_scanner: Starting Bluetooth Decision-Based Advertising Filtering scanner sample
   ...
   [00:00:00.280,000] <inf> dbaf_scanner: Bluetooth initialized
   [00:00:00.285,000] <inf> dbaf_scanner: Decision instructions set to: any of my devices
   [00:00:00.290,000] <inf> dbaf_scanner: Scanning started (DBAF only, filter: any of my devices)
   [00:00:00.290,000] <inf> dbaf_scanner: Button 0: cycle DBAF filter (any of my devices / state = alarm / alarm OR nearby)
   [00:00:00.290,000] <inf> dbaf_scanner: Button 1: cycle scan mode (DBAF only / DBAF + normal / DBAF off)
   [00:00:01.290,000] <inf> dbaf_scanner: Reports per second: 7 (DBAF only, filter: any of my devices)
   [00:00:01.290,000] <inf> dbaf_scanner:   DBAF adv: R:4A:12:9C:80:3E:51: 7 packets, avg RSSI -42 dBm, state normal (0x00)
   [00:00:31.290,000] <inf> dbaf_scanner: Reports per second: 7 (DBAF only, filter: any of my devices)
   [00:00:31.290,000] <inf> dbaf_scanner:   DBAF adv: R:6F:88:14:D2:71:A3: 7 packets, avg RSSI -43 dBm, state normal (0x00)
   [00:00:35.010,000] <inf> dbaf_scanner: Decision instructions set to: state = alarm
   [00:00:36.290,000] <inf> dbaf_scanner: Reports per second: 0 (DBAF only, filter: state = alarm)
   [00:00:43.290,000] <inf> dbaf_scanner: Reports per second: 7 (DBAF only, filter: state = alarm)
   [00:00:43.290,000] <inf> dbaf_scanner:   DBAF adv: R:6F:88:14:D2:71:A3: 7 packets, avg RSSI -42 dBm, state alarm (0x01)
   [00:00:50.100,000] <inf> dbaf_scanner: Scanning started (DBAF + normal, filter: state = alarm)
   [00:00:51.290,000] <inf> dbaf_scanner: Reports per second: 55 (DBAF + normal, filter: state = alarm)
   [00:00:51.290,000] <inf> dbaf_scanner:   DBAF adv: R:6F:88:14:D2:71:A3: 7 packets, avg RSSI -42 dBm, state alarm (0x01)
   [00:00:55.000,000] <inf> dbaf_scanner: Scanning started (DBAF off)
   [00:00:56.290,000] <inf> dbaf_scanner: Reports per second: 48 (DBAF off)

Dependencies
************

This sample uses the following |NCS| library:

* :ref:`dk_buttons_and_leds_readme`

It uses the following `sdk-nrfxlib`_ library:

* :ref:`nrfxlib:softdevice_controller`

It uses the following Zephyr libraries:

* :ref:`zephyr:bluetooth_api`:

  * :ncs-file:`zephyr:/include/zephyr/bluetooth/addr.h`
  * :ncs-file:`zephyr:/include/zephyr/bluetooth/bluetooth.h`
  * :ncs-file:`zephyr:/include/zephyr/bluetooth/decision.h`
  * :ncs-file:`zephyr:/include/zephyr/bluetooth/gap.h`

* :ref:`zephyr:kernel_api`:

  * :ncs-file:`zephyr:/include/zephyr/kernel.h`

* :ref:`zephyr:logging_api`:

  * :ncs-file:`zephyr:/include/zephyr/logging/log.h`
