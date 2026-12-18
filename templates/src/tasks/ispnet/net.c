/**
 *  miaofng@2022-05-17 initial version
 *  port from wch evt board
 */

#include <stdio.h>
#include <string.h>
#include "CH57x_common.h"
#include "core_cm0.h"
#include "CH57xNET.H"
#include "ispnet.h"

#define KEEPLIVE_ENABLE					  1
#define PRINT printf

__align(16)UINT8	CH57xMACRxDesBuf[(RX_QUEUE_ENTRIES )*16];
__align(4) UINT8	CH57xMACRxBuf[RX_QUEUE_ENTRIES*RX_BUF_SIZE];
__align(4) SOCK_INF SocketInf[CH57xNET_MAX_SOCKET_NUM];

UINT16 MemNum[8] = {
	CH57xNET_NUM_IPRAW,
	CH57xNET_NUM_UDP,
	CH57xNET_NUM_TCP,
	CH57xNET_NUM_TCP_LISTEN,
	CH57xNET_NUM_TCP_SEG,
	CH57xNET_NUM_IP_REASSDATA,
	CH57xNET_NUM_PBUF,
	CH57xNET_NUM_POOL_BUF
};

UINT16 MemSize[8] = {
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_IPRAW_PCB),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_UDP_PCB),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_TCP_PCB),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_TCP_PCB_LISTEN),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_TCP_SEG),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_IP_REASSDATA),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_PBUF) + CH57xNET_MEM_ALIGN_SIZE(0),
	CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_PBUF) + CH57xNET_MEM_ALIGN_SIZE(CH57xNET_SIZE_POOL_BUF)
};

__align(4)UINT8 Memp_Memory[CH57xNET_MEMP_SIZE];
__align(4)UINT8 Mem_Heap_Memory[CH57xNET_RAM_HEAP_SIZE];
__align(4)UINT8 Mem_ArpTable[CH57xNET_RAM_ARP_TABLE_SIZE];

#define RECE_BUF_LEN 536
UINT8 MACAddr[6]= {0x84,0xc2,0xe4,0x02,0x03,0x04};

/*
UINT8 IPAddr[4] = {192,168,1,200};
UINT8 GWIPAddr[4]={192,168,1,1};
UINT8 IPMask[4] = {255,255,255,0};
*/

UINT16 CH57xNET_LEDCONN=0x0010;
UINT16 CH57xNET_LEDDATA=0x0080;

UINT8 SocketId;
UINT8 SocketRecvBuf[CH57xNET_MAX_SOCKET_NUM][RECE_BUF_LEN];
UINT8 MyBuf[RECE_BUF_LEN];

void ETH_IRQHandler(void)
{
	CH57xNET_ETHIsr();
}

void net_isr_10ms(void)
{
	CH57xNET_TimeIsr(CH57xNETTIMEPERIOD);
}

void mStopIfError(UINT8 iError)
{
	if (iError == CH57xNET_ERR_SUCCESS) return;
	PRINT("mStopIfError: %02X\r\n", (UINT16)iError);
}

void CH57xNET_CreatTcpSocket(int port)
{
	UINT8 i;
	SOCK_INF TmpSocketInf;

	memset((void *)&TmpSocketInf,0,sizeof(SOCK_INF));
	TmpSocketInf.SourPort = port;
	TmpSocketInf.ProtoType = PROTO_TYPE_TCP;
	TmpSocketInf.RecvStartPoint = (UINT32)SocketRecvBuf;
	TmpSocketInf.RecvBufLen = RECE_BUF_LEN ;
	i = CH57xNET_SocketCreat(&SocketId,&TmpSocketInf);
	SocketInf[SocketId].SockIndex = SocketId;
	CH57xNET_ModifyRecvBuf(SocketId, (UINT32)SocketRecvBuf[SocketId], RECE_BUF_LEN);
	mStopIfError(i);

#ifdef  KEEPLIVE_ENABLE
	CH57xNET_SocketSetKeepLive( SocketId, 1 );
#endif

	i = CH57xNET_SocketListen(SocketId);
	mStopIfError(i);
	i = CH57xNET_SetSocketTTL( SocketId,128 );
	mStopIfError(i);
	printf("SocketId = %d\n", SocketId);
}

void net_on_recv_udp(struct _SCOK_INF *socinf, UINT32 ipaddr, UINT16 port, UINT8 *buf, UINT32 len)
{
	for(int i = 0; i < 4; i ++){
		socinf->IPAddr[i] = ipaddr & 0xff;
		ipaddr = ipaddr >> 8;
	}

	net_on_recv(socinf, buf, len);
}

SOCK_INF* CH57xNET_CreatUdpSocket(int port)
{
	UINT8 i;
	SOCK_INF TmpSocketInf;

	memset((void *)&TmpSocketInf,0,sizeof(SOCK_INF));
	TmpSocketInf.SourPort = port;
	TmpSocketInf.ProtoType = PROTO_TYPE_UDP;
	TmpSocketInf.RecvStartPoint = (UINT32)SocketRecvBuf;
	TmpSocketInf.RecvBufLen = RECE_BUF_LEN ;
	TmpSocketInf.AppCallBack = net_on_recv_udp;
	i = CH57xNET_SocketCreat(&SocketId,&TmpSocketInf);
	SocketInf[SocketId].SockIndex = SocketId;
	CH57xNET_ModifyRecvBuf(SocketId, (UINT32)SocketRecvBuf[SocketId], RECE_BUF_LEN);
	mStopIfError(i);
	return &SocketInf[SocketId];
}

#ifdef  KEEPLIVE_ENABLE
void net_initkeeplive(void)
{
	struct _KEEP_CFG  klcfg;

	klcfg.KLIdle = 20000;
	klcfg.KLIntvl = 10000;
	klcfg.KLCount = 5;
	CH57xNET_ConfigKeepLive(&klcfg);
}
#endif

UINT8 CH57xNET_LibInit(/*const*/ UINT8 *ip,/*const*/ UINT8 *gwip,/*const*/ UINT8 *mask,/*const*/ UINT8 *macaddr)
{
	UINT8 i;
	struct _CH57x_CFG cfg;

	if(CH57xNET_GetVer() != CH57xNET_LIB_VER)return 0xfc;
	CH57xNETConfig = LIB_CFG_VALUE;
	cfg.RxBufSize = RX_BUF_SIZE;
	cfg.TCPMss   = CH57xNET_TCP_MSS;
	cfg.HeapSize = CH57x_MEM_HEAP_SIZE;
	cfg.ARPTableNum = CH57xNET_NUM_ARP_TABLE;
	cfg.MiscConfig0 = CH57xNET_MISC_CONFIG0;
	CH57xNET_ConfigLIB(&cfg);
	i = CH57xNET_Init(ip,gwip,mask,macaddr);
#ifdef  KEEPLIVE_ENABLE
	net_initkeeplive( );
#endif
	return (i);
}

void net_send(SOCK_INF *sock, uint8_t *data, int n)
{
	int sent, sent_total = 0;
	if(sock == NULL)
		return;
	if(sock->ScokStatus == SOCK_STAT_CLOSED)
		return;

	while(sent_total < n) {
		sent = n - sent_total;
		if(sock->ProtoType == PROTO_TYPE_UDP) CH57xNET_SocketUdpSendTo(
			sock->SockIndex,
			&data[sent_total],
			&sent,
			sock->IPAddr,
			sock->SourPort + 1
		);
		else CH57xNET_SocketSend(
			sock->SockIndex,
			&data[sent_total],
			&sent
		);
		sent_total += sent;
	}
}

void CH57xNET_HandleSockInt(UINT8 sockeid, UINT8 irq_flag)
{
	UINT32 len;
	UINT8 *p = MyBuf;

	if(irq_flag & SINT_STAT_RECV) {
		len = CH57xNET_SocketRecvLen(sockeid,NULL);
		//PRINT("Receive Len = %d\r\n",len);
		CH57xNET_SocketRecv(sockeid, MyBuf, &len);
		net_on_recv(&SocketInf[sockeid], MyBuf, len);
	}

	if(irq_flag & SINT_STAT_CONNECT) {
		PRINT("TCP Connect Success\n");
		CH57xNET_ModifyRecvBuf(sockeid, (UINT32)SocketRecvBuf[sockeid], RECE_BUF_LEN);
		SocketInf[sockeid].SockIndex = sockeid;
	}

	if(irq_flag & SINT_STAT_DISCONNECT) {
		//PRINT("TCP Disconnect\n");
		if(sock_ctrl == &SocketInf[sockeid]) sock_ctrl = NULL;
		if(sock_uart == &SocketInf[sockeid]) sock_uart = NULL;
	}

	if(irq_flag & SINT_STAT_TIM_OUT) {
		//PRINT("TCP Timout\n");
		if(sock_ctrl == &SocketInf[sockeid]) sock_ctrl = NULL;
		if(sock_uart == &SocketInf[sockeid]) sock_uart = NULL;
	}
}

void CH57xNET_HandleGlobalInt(void)
{
	UINT8 irq_flag;
	UINT8 i;
	UINT8 irq_flag_g;

	irq_flag_g = CH57xNET_GetGlobalInt();
	if(irq_flag_g & GINT_STAT_UNREACH) {
		PRINT("UnreachCode  = %d\n", CH57xInf.UnreachCode);
		PRINT("UnreachProto = %d\n", CH57xInf.UnreachProto);
		PRINT("UnreachPort  = %d\n", CH57xInf.UnreachPort);
	}

	if(irq_flag_g & GINT_STAT_IP_CONFLI) {
	}

	if(irq_flag_g & GINT_STAT_PHY_CHANGE) {
		i = CH57xNET_GetPHYStatus();
		PRINT("GINT_STAT_PHY_CHANGE %02x\n",i);
	}

	if(irq_flag_g & GINT_STAT_SOCKET) {
		for(i = 0; i < CH57xNET_MAX_SOCKET_NUM; i ++) {
			irq_flag = CH57xNET_GetSocketInt(i);
			if(irq_flag) CH57xNET_HandleSockInt(i, irq_flag);
		}
	}
}

void GetMacAddr(UINT8 *pMAC)
{
	uint8_t transbuf[6];
	GetMACAddress(transbuf);
	for(int i = 0; i < 6; i ++) {
		pMAC[5-i]=transbuf[i];
	}
}

static uint8_t net_state;

void net_init(void)
{
	net_state = NET_WAIT_LINK;
	GetMacAddr(MACAddr);
	uint8_t i = CH57xNET_LibInit(
		ispnet_ip,
		ispnet_gw,
		ispnet_nm,
		MACAddr
	);
	mStopIfError(i);

	PRINT("CH57xNETLibInit Success\r\n");
	NVIC_EnableIRQ(ETH_IRQn);
}

void net_update(void)
{
	if(net_state == NET_WAIT_LINK) {
		if(CH57xInf.PHYStat >= 2) {
			CH57xNET_CreatTcpSocket(PORT_UART);
			CH57xNET_CreatTcpSocket(PORT_CTRL);
			sock_udp = CH57xNET_CreatUdpSocket(PORT_CTRL);
			net_state = NET_READY;
		}
	}

	if(net_state == NET_READY) {
		CH57xNET_MainTask();
		if(CH57xNET_QueryGlobalInt()) {
			CH57xNET_HandleGlobalInt();
		}
	}
}
