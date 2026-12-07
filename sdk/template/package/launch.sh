#!/bin/sh
# Started by Onion Soup from App/<AppId>/. The game writes its log next to itself.
cd "$(dirname "$0")"
# MI_* hardware libraries live in /config/lib on the Miyoo
export LD_LIBRARY_PATH="/config/lib:/customer/lib:$LD_LIBRARY_PATH"
./game > log.txt 2>&1
