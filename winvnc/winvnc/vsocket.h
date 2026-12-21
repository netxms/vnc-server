// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2001 HorizonLive.com, Inc. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// VSocket.h

// RFB V3.0

// The VSocket class provides simple socket functionality,
// independent of platform. Hurrah.

//#define FLOWCONTROL

class VSocket;
extern BOOL G_ipv6_allowed;
#if (!defined(_ATT_VSOCKET_DEFINED))
#define _ATT_VSOCKET_DEFINED

#include "vtypes.h"
#include <winsock2.h>
#include <windows.h>
////////////////////////////
#include <iphlpapi.h>
extern "C" {
        typedef ULONG (WINAPI *t_GetPerTcpConnectionEStats)(
                PMIB_TCPROW Row, TCP_ESTATS_TYPE EstatsType,
                PUCHAR Rw, ULONG RwVersion, ULONG RwSize,
                PUCHAR Ros, ULONG RosVersion, ULONG RosSize,
                PUCHAR Rod, ULONG RodVersion, ULONG RodSize);
       typedef ULONG (WINAPI *t_SetPerTcpConnectionEStats)(
                PMIB_TCPROW Row, TCP_ESTATS_TYPE EstatsType,
                PUCHAR Rw, ULONG RwVersion, ULONG RwSize,
				ULONG Offset);
}

// Socket implementation

// Create one or more VSocketSystem objects per application
class VSocketSystem
{
public:
	VSocketSystem();
	~VSocketSystem();
	VBool Initialised() {return m_status;};
private:
	VBool m_status;
};

// The main socket class
class VSocket
{
public:
  // Constructor/Destructor
  VSocket();
  virtual ~VSocket();

  // Create
  //        Create a socket and attach it to this VSocket object
  VBool Create(); //IPv4
  VBool CreateConnect(const VString address, const VCard port); //IPv6
  VBool CreateBindConnect(const VString address, const VCard port);//IPv6
  VBool	CreateBindListen(const VCard port, const VBool localOnly = VFalse);//IPv6


  // Shutdown
  //        Shutdown the currently attached socket

  VBool Shutdown(); //IPv6  iPV4
  VBool ShutdownIPV6(); //IPv6  iPV4
  VBool ShutdownIPV4(); //IPv6  iPV4
  VBool Shutdown4(); //IPv6
  VBool Shutdown6(); //IPv6


  // Close
  //        Close the currently attached socket
  VBool Close() ;//IPv6  iPV4
  VBool CloseIPV6();//IPv6  iPV4
  VBool CloseIPV4();//IPv6  iPV4
  VBool Close4(); //IPv6
  VBool Close6(); //IPv6


  // Bind
  //        Bind the attached socket to the specified port
  //		If localOnly is VTrue then the socket is bound only
  //        to the loopback adapter.
  VBool Bind4(const VCard port, const VBool localOnly=VFalse); //IPv6
  VBool Bind6(const VCard port, const VBool localOnly=VFalse); //IPv6
  VBool Bind(const VCard port, const VBool localOnly=VFalse); //IPv6


  // Connect
  //        Make a stream socket connection to the specified port
  //        on the named machine.
  VBool Connect(const VString address, const VCard port); //IPv4


  // Listen
  //        Set the attached socket to listen for connections

  VBool Listen4();//IPv6
  VBool Listen6();//IPv6
  VBool Listen();//IPv6


  // Accept
  //        If the attached socket is set to listen then this
  //        call blocks waiting for an incoming connection, then
  //        returns a new socket object for the new connection

  VSocket *Accept(); // IPv6 IPv4
  VSocket* AcceptIPV6(); // IPv6 IPv4
  VSocket* AcceptIPV4(); // IPv6 IPv4
  VSocket *Accept4(); // IPv6
  VSocket *Accept6(); // IPv6


  // GetPeerName
  //        If the socket is connected then this returns the name
  //        of the machine to which it is connected.
  //        This string MUST be copied before the next socket call...
  VString GetPeerName(bool naam);// IPv6 IPv4
  VString GetPeerNameIPV6(bool naam);// IPv6 IPv4
  VString GetPeerNameIPV4(bool naam);// IPv6 IPv4
  VString GetPeerName4(bool naam);// IPv6
  VString GetPeerName6(bool naam);// IPv6


  // GetSockName
  //		If the socket exists then the name of the local machine
  //		is returned. This string MUST be copied before the next
  //		socket call!
  VString GetSockName();// IPv6 IPv4
  VString GetSockNameIPV6();// IPv6 IPv4
  VString GetSockNameIPV4();// IPv6 IPv4
  VString GetSockName4();// IPv6
  VString GetSockName6();// IPv6

  // Resolve
  //        Uses the Winsock API to resolve the supplied DNS name to
  //        an IP address and returns it as an Int32

  static VCard32 Resolve4(const VString name);// IPv6
  static bool Resolve6(const VString name, in6_addr * addr);// IPv6
  static VCard32 Resolve(const VString name);// IPv4


  // SetTimeout
  //        Sets the socket timeout on reads and writes.

  VBool SetTimeout(VCard32 msecs);// IPv6 IPv4
  VBool SetTimeoutIPV6(VCard32 msecs);// IPv6 IPv4
  VBool SetTimeoutIPV4(VCard32 msecs);// IPv6 IPv4



  VBool SetTimeout4(VCard32 msecs);// IPv6
  VBool SetTimeout6(VCard32 msecs);// IPv6

  // adzm 2010-08

  VBool SetDefaultSocketOptions4();// IPv6
  VBool SetDefaultSocketOptions6();// IPv6
  VBool SetDefaultSocketOptions();// IPv4


  // adzm 2010-08
  static void SetSocketKeepAliveTimeoutDefault(int timeout) { m_defaultSocketKeepAliveTimeout = timeout; }




 
  VInt Send(const char *buff, const VCard bufflen);
  VInt SendIPV6(const char* buff, const VCard bufflen);
  VInt SendIPV4(const char* buff, const VCard bufflen);
  VInt SendQueued(const char *buff, const VCard bufflen);
  VInt SendQueuedIPV6(const char* buff, const VCard bufflen);
  VInt SendQueuedIPV4(const char* buff, const VCard bufflen);
  VInt Read(char *buff, const VCard bufflen);
  VInt ReadIPV6(char* buff, const VCard bufflen);
  VInt ReadIPV4(char* buff, const VCard bufflen);
  VBool SendExact(const char *buff, const VCard bufflen);
  VBool SendExactIPV6(const char* buff, const VCard bufflen);
  VBool SendExactIPV4(const char* buff, const VCard bufflen);
  VBool SendExactQueue(const char *buff, const VCard bufflen);
  VBool SendExactQueueIPV6(const char* buff, const VCard bufflen);
  VBool SendExactQueueIPV4(const char* buff, const VCard bufflen);
  VBool ReadExact(char *buff, const VCard bufflen);
  VBool ReadExactIPV4(char* buff, const VCard bufflen);
  VBool ReadExactIPV6(char* buff, const VCard bufflen);
  VBool ClearQueue();
  VBool ClearQueueIPV6();
  VBool ClearQueueIPV4();

  VInt SendSock(const char *buff, const VCard bufflen, SOCKET allsock);
  VInt SendQueuedSock(const char *buff, const VCard bufflen, SOCKET allsock);
  VInt ReadSock(char *buff, const VCard bufflen, SOCKET allsock);
  VBool SendExactSock(const char *buff, const VCard bufflen, SOCKET allsock);
  VBool SendExactQueueSock(const char *buff, const VCard bufflen, SOCKET allsock);
  VBool ReadExactSock(char *buff, const VCard bufflen, SOCKET allsock);
  VBool ClearQueueSock(SOCKET allsock);

  ////////////////////////////
  // Internal structures
protected:
  // The internal socket id
    SOCKET sock4;
    SOCKET sock6;
    SOCKET sock;


  char queuebuffer[9000];
  DWORD queuebuffersize;

  // adzm 2010-08
  static int m_defaultSocketKeepAliveTimeout;

  bool							GetOptimalSndBuf();
  unsigned int							G_SENDBUFFER;
};

#endif // _ATT_VSOCKET_DEFINED
