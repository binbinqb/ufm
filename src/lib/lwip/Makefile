inc-y += src/include/

ifeq ($(CONFIG_WITH_RTOS),y)
obj-y += port-os/
else
obj-y += port-nosys/
endif

obj-y += src/netif/ethernet.o

obj-y += src/core/altcp.o
obj-y += src/core/altcp_alloc.o
obj-y += src/core/altcp_tcp.o
obj-y += src/core/def.o
obj-y += src/core/dns.o
obj-y += src/core/inet_chksum.o
obj-y += src/core/init.o
obj-y += src/core/ip.o
obj-y += src/core/ipv4
obj-y += src/core/ipv6
obj-y += src/core/mem.o
obj-y += src/core/memp.o
obj-y += src/core/netif.o
obj-y += src/core/pbuf.o
obj-y += src/core/raw.o
obj-y += src/core/stats.o
obj-y += src/core/sys.o
obj-y += src/core/tcp.o
obj-y += src/core/tcp_in.o
obj-y += src/core/tcp_out.o
obj-y += src/core/timeouts.o
obj-y += src/core/udp.o

ifeq ($(CONFIG_LWIP_IPV4),y)
	obj-y += src/core/ipv4/acd.o
	obj-y += src/core/ipv4/autoip.o
	obj-y += src/core/ipv4/dhcp.o
	obj-y += src/core/ipv4/etharp.o
	obj-y += src/core/ipv4/icmp.o
	obj-y += src/core/ipv4/igmp.o
	obj-y += src/core/ipv4/ip4.o
	obj-y += src/core/ipv4/ip4_addr.o
	obj-y += src/core/ipv4/ip4_frag.o
endif

ifeq ($(CONFIG_LWIP_IPV6),y)
	obj-y += src/core/ipv6/dhcp6.o
	obj-y += src/core/ipv6/ethip6.o
	obj-y += src/core/ipv6/icmp6.o
	obj-y += src/core/ipv6/inet6.o
	obj-y += src/core/ipv6/ip6.o
	obj-y += src/core/ipv6/ip6_addr.o
	obj-y += src/core/ipv6/ip6_frag.o
	obj-y += src/core/ipv6/mld6.o
	obj-y += src/core/ipv6/nd6.o
endif

ifeq ($(CONFIG_LWIP_SOCKET),y)
	obj-y += src/api/api_lib.o
	obj-y += src/api/api_msg.o
	obj-y += src/api/err.o
	obj-y += src/api/if_api.o
	obj-y += src/api/netbuf.o
	obj-y += src/api/netdb.o
	obj-y += src/api/netifapi.o
	obj-y += src/api/sockets.o
	obj-y += src/api/tcpip.o
endif
