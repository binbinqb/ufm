#!/usr/bin/env python
#coding: utf8

import subprocess
import shlex
import time

cmdline_monitor = "sudo -u pi /boot/hpsub/monitor"
cmdline_upgrade = "timeout 3.0 /boot/hpsub/upgrade"

deadline_monitor = time.time() - 1.0
deadline_upgrade = time.time() - 1.0
while True:
	now = time.time()

	if deadline_upgrade < now:
		deadline_upgrade = now + 60.0
		print subprocess.call(shlex.split(cmdline_upgrade))

	if deadline_monitor < now:
		deadline_monitor = now + 1.0
		print subprocess.call(shlex.split(cmdline_monitor))

	time.sleep(1.0)
