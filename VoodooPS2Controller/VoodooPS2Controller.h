/*
 * Copyright (c) 1998-2000 Apple Computer, Inc. All rights reserved.
 *
 * @APPLE_LICENSE_HEADER_START@
 *
 * The contents of this file constitute Original Code as defined in and
 * are subject to the Apple Public Source License Version 1.1 (the
 * "License").  You may not use this file except in compliance with the
 * License.  Please obtain a copy of the License at
 * http://www.apple.com/publicsource and read it before using this file.
 *
 * This Original Code and all software distributed under the License are
 * distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY KIND, EITHER
 * EXPRESS OR IMPLIED, AND APPLE HEREBY DISCLAIMS ALL SUCH WARRANTIES,
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE OR NON-INFRINGEMENT.  Please see the
 * License for the specific language governing rights and limitations
 * under the License.
 *
 * @APPLE_LICENSE_HEADER_END@
 */

#ifndef _APPLEPS2CONTROLLER_H
#define _APPLEPS2CONTROLLER_H

#include <libkern/version.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include "ApplePS2Device.h"

class ApplePS2KeyboardDevice;

// Enable dynamic "second chance" re-ordering of input stream data if a
// command response fails to match the expected byte (prevents dropped keys).
#define OUT_OF_ORDER_DATA_CORRECTION_FEATURE 1

#define kIRQ_Keyboard           1
#define kIPL_Keyboard           6
#define kDataDelay              7

#define kDataPort               0x60
#define kCommandPort            0x64

#define kOutputReady            0x01
#define kInputBusy              0x02
#define kSystemFlag             0x04
#define kCommandLastSent        0x08
#define kKeyboardInhibited      0x10
#define kMouseData              0x20    // aux port data (discarded)

#define kDisableDevice          "DisableDevice"
#define kPlatformProfile        "Platform Profile"
#define kDefault                "Default"
#ifdef DEBUG
#define kMergedConfiguration    "Merged Configuration"
#endif

// ps2rst flags
#define RESET_CONTROLLER_ON_BOOT    1
#define RESET_CONTROLLER_ON_WAKEUP  2

class IOACPIPlatformDevice;

enum {
    kPS2PowerStateSleep  = 0,
    kPS2PowerStateDoze   = 1,
    kPS2PowerStateNormal = 2,
    kPS2PowerStateCount
};

enum {
    kPS2KbdIdx = 0,
    kPS2NubsCount = 1
};

class EXPORT ApplePS2Controller : public IOService
{
  typedef IOService super;
  OSDeclareDefaultStructors(ApplePS2Controller);

private:
  IOWorkLoop *             _workLoop {nullptr};
  IOCommandGate*           _cmdGate {nullptr};
  IOInterruptEventSource * _interruptSourceQueue {nullptr};
  queue_head_t             _requestQueue {nullptr};
  IOLock*                  _requestQueueLock {nullptr};
  IOLock*                  _cmdbyteLock {nullptr};

  bool                     _interruptInstalledKeyboard {false};
  int                      _ignoreInterrupts {0};
  int                      _ignoreOutOfOrder {0};

  ApplePS2Device *         _devices [kPS2NubsCount] {nullptr};

  thread_call_t            _powerChangeThreadCall {0};
  thread_call_t            _nubRegisterThreadCall {0};
  UInt32                   _currentPowerState {kPS2PowerStateNormal};
  bool                     _hardwareOffline {false};
  bool                     _suppressTimeout {false};
  int                      _wakedelay {10};

  int                      _resetControllerFlag {RESET_CONTROLLER_ON_BOOT | RESET_CONTROLLER_ON_WAKEUP};

  virtual PS2InterruptResult _dispatchDriverInterrupt(UInt8 data);
  virtual void dispatchDriverInterrupt(UInt8 data);
  void handleInterrupt();
  virtual void processRequest(PS2Request * request);
  virtual void processRequestQueue(IOInterruptEventSource *, int);

#if OUT_OF_ORDER_DATA_CORRECTION_FEATURE
  virtual UInt8 readDataPort(UInt8 expectedByte);
#endif
  virtual UInt8 readDataPort();
  virtual void  writeCommandPort(UInt8 byte);
  virtual void  writeDataPort(UInt8 byte);
  void resetController(void);
  void flushDataPort(void);
  void resetDevices(void);

  static void interruptHandlerKeyboard(OSObject*, void* refCon, IOService*, int);

  static void setPowerStateCallout(thread_call_param_t param0,
                                   thread_call_param_t param1);
  static void registerNubCallout(thread_call_param_t param0,
                                 thread_call_param_t param1);
  static IOReturn setPowerStateAction(OSObject * target,
                                      void * arg0, void * arg1,
                                      void * arg2, void * arg3);
  virtual void setPowerStateGated(UInt32 newPowerState);
  virtual void dispatchDriverPowerControl(UInt32 whatToDo);
  void free(void) override;
  IOReturn setPropertiesGated(OSObject* props);
  void submitRequestAndBlockGated(PS2Request* request);

public:
  bool init(OSDictionary * properties) override;
  ApplePS2Controller* probe(IOService* provider, SInt32* score) override;
  bool start(IOService * provider) override;
  void stop(IOService * provider) override;

  IOWorkLoop * getWorkLoop() const override;

  virtual void installInterruptAction(size_t port);
  virtual void uninstallInterruptAction(size_t port);

  virtual PS2Request*  allocateRequest(int max = kMaxCommands);
  virtual void         freeRequest(PS2Request * request);
  virtual bool         submitRequest(PS2Request * request);
  virtual void         submitRequestAndBlock(PS2Request * request);
  virtual UInt8        setCommandByte(UInt8 setBits, UInt8 clearBits);
  void setCommandByteGated(PS2Request* request);

  IOReturn setPowerState(unsigned long powerStateOrdinal,
                                 IOService *   policyMaker) override;
  IOReturn setProperties(OSObject* props) override;
  virtual void lock();
  virtual void unlock();

  virtual OSDictionary* makeConfigurationNode(OSDictionary* list, const char* section);
};

#endif /* _APPLEPS2CONTROLLER_H */
