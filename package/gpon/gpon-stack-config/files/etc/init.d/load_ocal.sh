#!/bin/sh /etc/rc.common
# Copyright (C) 2007 OpenWrt.org
# Copyright (C) 2011 lantiq.com
START=34
#
# ocal, the optical CALIBRATION daemon (OUR code since #589; a module of omci_ngd since TASKS #657 C6 — see below), and stock's
# env arms at START=34 (stock2: 89; ours right after S20network with the rest of the GPON chain, #482). Ported from stock 2026-08-10 (#111 / #182; the record:
# port_scoping/r139_prediction_2026-08-10.txt).
#
# 🔴🔴 ONE ARM OF STOCK'S SCRIPT IS DELIBERATELY OMITTED — BENCH_DEVIATION, reason below.
# Stock's tail does, when `asc0 == 1` and isTod_init is not "true":
#     echo 2  > /sys/class/gpio/export ; echo low > /sys/class/gpio/gpio2/direction
#     echo 32 > /sys/class/gpio/export ; echo low > /sys/class/gpio/gpio32/direction
# MEASURED on this spare 2026-08-10 via `/usr/sbin/fw_printenv`:
#     bertEnable=0 · is1PPS_mode NOT DEFINED · isTod_init NOT DEFINED · asc0=1
# so that arm WOULD execute, and our clone ships a real /usr/sbin/fw_printenv, so it would
# resolve. Driving GPIO 2 and 32 low is stock's ASC0 pad remux — i.e. it is precisely the
# documented mechanism by which STOCK DISABLES ITS OWN SERIAL CONSOLE (project note
# "stock remuxes the ASC0 pads away at probe"). On the bench, serial is the spare's ONLY
# hard-recovery path and a wedge there needs a physical re-seat, which is the one failure this
# project treats as worth pausing for. We already deviate from stock here by keeping serial
# alive, so omitting this arm is consistent with an existing, deliberate deviation.
# ⇒ RE-EVAL TRIGGER: restore this arm only for a FLASHED production image that no longer needs
#   the serial console for recovery (#104). Never for a bench RAM boot.
#
# The bert / 1PPS / TOD arms (`config_onu boot ocal`, service_started below) are kept faithful. With the env measured above they are all
# inert, but they are cheap and they are what stock does, so a future unit with those variables
# set behaves like stock rather than like a subset of it.
#
# #CLONE-DELTA(the omci_ngd supervisor) (TASKS #657 C6, W933): the SERVER itself runs inside omci_ngd (/etc/init.d/omci_ngd,
# START=21; ocal's pipe server on threads of its own, no restart — as this script's procd instance had none since W534, and
# stock2's `ocal > /dev/console 2> /dev/console &` before it; its console lines go to the system log as "ocal[pid]: …"). What
# stays here is stock's tail: the env arms below, at this script's old place (S34). A procd service still, without an instance,
# so service_started runs after start as it did.
USE_PROCD=1


start_service() {
	:
}

# #CLONE-DELTA(native bring-up) (TASKS #657 step B, W888 §6 item 4 / W889 F-a; DEVIATIONS §G "native bring-up"): stock's
#   env arms (bertEnable=1: sleep 10, `optic bertms 23`, `optic berte`; is1PPS_mode=true: `onu gpetpcs 2 0 0 0 0`;
#   isTod_init=true: `onu gpetpcs 2|0 3 0 0 0`, sleep 2, `onu gpeti 4095 100 1` — each failure echoed as before; the stty and the
#   asc0 GPIO arm stay omitted, see above) are step B of `config_onu boot` (omci-utils-ng src/config_onu/boot/cb_steps.c
#   cb_step_ocal_env), run here, where they ran right after procd was handed the instance (until W933). `--at-boot`: the verb refuses a
#   hardware stage without it; `1000>&-`: procd's lock fd is not handed to it (W898 F7).
service_started() {
	config_onu boot ocal --at-boot 1000>&-
}
