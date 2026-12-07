#!/bin/bash
base=$(git rev-parse --show-toplevel)
cd $base/cores/rp2040/lwip-wrappers
for i in pbuf raw tcp udp netif dns dhcp igmp mld6 timeouts; do
    ../../../tools/makewrapper.py  -s ../../../pico-sdk/lib/lwip/src/include/lwip/$i.h -p wrap_$i -u
done
for i in mdns sntp lwiperf; do
    ../../../tools/makewrapper.py  -s ../../../pico-sdk/lib/lwip/src/include/lwip/apps/$i.h -p wrap_$i -u
done
../../../tools/makewrapper.py -s ../../../pico-sdk/lib/lwip/src/include/netif/ethernet.h -p wrap_ethernet -u
