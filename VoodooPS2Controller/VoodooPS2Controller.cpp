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

// Acer SF514-54GT keyboard-only PS/2 controller.
// Mouse/aux port, multiplexer, SMBus companion and OEM platform profiles removed.

#define DISABLE_CLOCKS_IRQS_BEFORE_SLEEP 1
#define FULL_INIT_AFTER_WAKE 1

#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>

#include "ApplePS2KeyboardDevice.h"
#include "VoodooPS2Controller.h"

static const IOPMPowerState PS2PowerStateArray[ kPS2PowerStateCount ] =
{
    { 1,0,0,0,0,0,0,0,0,0,0,0 },
    { 1,kIOPMDeviceUsable, kIOPMDoze, kIOPMDoze, 0,0,0,0,0,0,0,0 },
    { 1,kIOPMDeviceUsable, IOPMPowerOn, IOPMPowerOn, 0,0,0,0,0,0,0,0 }
};

// =============================================================================
// Interrupt-Time Support Functions
//

//static
void ApplePS2Controller::interruptHandlerKeyboard(OSObject*, void* refCon, IOService*, int)
{
  ApplePS2Controller* me = (ApplePS2Controller*)refCon;
  if (me->_ignoreInterrupts)
    return;

  me->handleInterrupt();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::handleInterrupt()
{
  while (1)
  {
    bool enable = ml_set_interrupts_enabled(false);
    IODelay(kDataDelay);
    UInt8 status = inb(kCommandPort);

    if (!(status & kOutputReady))
    {
      ml_set_interrupts_enabled(enable);
      break;
    }

    IODelay(kDataDelay);
    UInt8 data = inb(kDataPort);
    ml_set_interrupts_enabled(enable);

    if (!(status & kMouseData))
      dispatchDriverInterrupt(data);
  }
}

// =============================================================================
// ApplePS2Controller Class Implementation
//

OSDefineMetaClassAndStructors(ApplePS2Controller, IOService);

bool ApplePS2Controller::init(OSDictionary* dict)
{
  if (!super::init(dict))
      return false;

  static_assert(sizeof(PS2Request) == sizeof(TPS2Request<0>), "Invalid PS2Request size");
  static_assert(offsetof(PS2Request,commands) == offsetof(TPS2Request<>,commands), "Invalid PS2Request commands offset");

  _cmdbyteLock = IOLockAlloc();
  if (!_cmdbyteLock)
      return false;

  queue_init(&_requestQueue);
  return true;
}

ApplePS2Controller* ApplePS2Controller::probe(IOService* provider, SInt32* probeScore)
{
    if (!super::probe(provider, probeScore))
        return 0;

    OSDictionary* list = OSDynamicCast(OSDictionary, getProperty(kPlatformProfile));
    OSDictionary* config = makeConfigurationNode(list, "Controller");
    setPropertiesGated(config);
    OSSafeReleaseNULL(config);

    return this;
}

void ApplePS2Controller::free(void)
{
    if (_cmdbyteLock)
    {
        IOLockFree(_cmdbyteLock);
        _cmdbyteLock = 0;
    }
    super::free();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

IOReturn ApplePS2Controller::setPropertiesGated(OSObject* props)
{
    OSDictionary* dict = OSDynamicCast(OSDictionary, props);
    if (!dict)
        return kIOReturnSuccess;

    if (OSNumber* num = OSDynamicCast(OSNumber, dict->getObject("WakeDelay")))
    {
        _wakedelay = (int)num->unsigned32BitValue();
        setProperty("WakeDelay", _wakedelay, 32);
    }
    return kIOReturnSuccess;
}

IOReturn ApplePS2Controller::setProperties(OSObject* props)
{
    if (_cmdGate)
    {
        IOReturn result = _cmdGate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &ApplePS2Controller::setPropertiesGated), props);
        if (kIOReturnSuccess != result)
            return result;
    }
    return kIOReturnSuccess;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::resetController()
{
    _suppressTimeout = true;
    UInt8 commandByte;

    // Disable keyboard clock, flush stale bytes, re-enable keyboard clock.
    writeCommandPort(kCP_DisableKeyboardClock);
    flushDataPort();
    writeCommandPort(kCP_EnableKeyboardClock);

    writeCommandPort(kCP_GetCommandByte);
    commandByte = readDataPort();

    writeCommandPort(kCP_TestController);
    readDataPort();
    writeCommandPort(kCP_TestKeyboardPort);
    readDataPort();

    // Keep kCB_DisableMouseClock untouched (matches upstream ps2kbdonly path).
    commandByte &= ~(kCB_EnableKeyboardIRQ | kCB_EnableMouseIRQ | kCB_DisableKeyboardClock);
    commandByte |= kCB_TranslateMode;
    writeCommandPort(kCP_SetCommandByte);
    writeDataPort(commandByte);
    _suppressTimeout = false;
}

// -- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::resetDevices()
{
    writeDataPort(kDP_SetDefaultsAndDisable);
    readDataPort();       // (discard acknowledge; success irrelevant)
}

// -- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::flushDataPort()
{
    while ( inb(kCommandPort) & kOutputReady )
    {
        IODelay(kDataDelay);
        inb(kDataPort);
        IODelay(kDataDelay);
    }
}

// -- - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

bool ApplePS2Controller::start(IOService * provider)
{
  if (!super::start(provider))
      return false;

  PE_parse_boot_argn("ps2rst", &_resetControllerFlag, sizeof(_resetControllerFlag));
  if (_resetControllerFlag & RESET_CONTROLLER_ON_BOOT) {
    resetController();
    resetDevices();
    flushDataPort();
  }

  _requestQueueLock = IOLockAlloc();
  if (!_requestQueueLock) goto fail;

  _workLoop = IOWorkLoop::workLoop();
  _cmdGate = IOCommandGate::commandGate(this);
  _interruptSourceQueue = IOInterruptEventSource::interruptEventSource( this,
      OSMemberFunctionCast(IOInterruptEventAction, this, &ApplePS2Controller::processRequestQueue));

  if ( !_workLoop || !_interruptSourceQueue || !_cmdGate ) goto fail;

  if ( _workLoop->addEventSource(_interruptSourceQueue) != kIOReturnSuccess ) goto fail;
  if ( _workLoop->addEventSource(_cmdGate) != kIOReturnSuccess ) goto fail;
  _interruptSourceQueue->enable();

  _powerChangeThreadCall = thread_call_allocate(
                           (thread_call_func_t)  setPowerStateCallout,
                           (thread_call_param_t) this );
  if ( !_powerChangeThreadCall ) goto fail;

  PMinit();
  registerPowerDriver( this, (IOPMPowerState *) PS2PowerStateArray, kPS2PowerStateCount );
  provider->joinPMtree(this);

  // Create the single keyboard nub.
  _devices[kPS2KbdIdx] = OSTypeAlloc(ApplePS2KeyboardDevice);
  if ( !_devices[kPS2KbdIdx]                    ||
       !_devices[kPS2KbdIdx]->init(kPS2KbdIdx)  ||
       !_devices[kPS2KbdIdx]->attach(this) )
  {
    OSSafeReleaseNULL(_devices[kPS2KbdIdx]);
    goto fail;
  }

  registerService();

  // With ApplePS2Keyboard merged into this kext, IOKit matches the keyboard
  // nub synchronously inside registerService(). Defer nub registration until
  // start() has returned so the match cannot re-enter ApplePS2Controller::start()
  // and stall boot.
  _nubRegisterThreadCall = thread_call_allocate(registerNubCallout, this);
  if (!_nubRegisterThreadCall)
    goto fail;
  thread_call_enter(_nubRegisterThreadCall);

  return true;

fail:
  stop(provider);
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::stop(IOService * provider)
{
  assert(!_interruptInstalledKeyboard);

  if (_nubRegisterThreadCall)
  {
    thread_call_cancel_wait(_nubRegisterThreadCall);
    thread_call_free(_nubRegisterThreadCall);
    _nubRegisterThreadCall = 0;
  }

  for (size_t i = 0; i < kPS2NubsCount; i++) {
    OSSafeReleaseNULL(_devices[i]);
  }

  OSSafeReleaseNULL(_interruptSourceQueue);
  OSSafeReleaseNULL(_cmdGate);
  OSSafeReleaseNULL(_workLoop);

  if (_requestQueueLock)
  {
    _hardwareOffline = true;
    processRequestQueue(0, 0);
    IOLockFree(_requestQueueLock);
    _requestQueueLock = 0;
  }

  if (_powerChangeThreadCall)
  {
    thread_call_free(_powerChangeThreadCall);
    _powerChangeThreadCall = 0;
  }

  PMstop();
  super::stop(provider);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

IOWorkLoop * ApplePS2Controller::getWorkLoop() const
{
    return _workLoop;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::installInterruptAction(size_t port)
{
  if (port != kPS2KbdIdx || _interruptInstalledKeyboard)
    return;

  setCommandByte(kCB_EnableKeyboardIRQ, 0);
  getProvider()->registerInterrupt(kIRQ_Keyboard, 0, interruptHandlerKeyboard, this);
  getProvider()->enableInterrupt(kIRQ_Keyboard);
  _interruptInstalledKeyboard = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::uninstallInterruptAction(size_t port)
{
  if (port != kPS2KbdIdx || !_interruptInstalledKeyboard)
    return;

  setCommandByte(0, kCB_EnableKeyboardIRQ);
  getProvider()->disableInterrupt(kIRQ_Keyboard);
  getProvider()->unregisterInterrupt(kIRQ_Keyboard);
  _interruptInstalledKeyboard = false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

PS2Request * ApplePS2Controller::allocateRequest(int max)
{
  assert(max > 0);
  return new(max) PS2Request;
}

EXPORT PS2Request::PS2Request()
{
  commandsCount = 0;
  completionTarget = 0;
  completionAction = 0;
  completionParam = 0;

#ifdef DEBUG
  chain.prev = 0;
  chain.next = 0;
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::freeRequest(PS2Request * request)
{
  delete request;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

UInt8 ApplePS2Controller::setCommandByte(UInt8 setBits, UInt8 clearBits)
{
    TPS2Request<1> request;
    request.commands[0].command = kPS2C_ModifyCommandByte;
    request.commands[0].setBits = setBits;
    request.commands[0].clearBits = clearBits;
    request.commandsCount = 1;
    assert(request.commandsCount <= countof(request.commands));
    _cmdGate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &ApplePS2Controller::setCommandByteGated), &request);
    return request.commands[0].oldBits;
}

void ApplePS2Controller::setCommandByteGated(PS2Request* request)
{
    UInt8 setBits = request->commands[0].setBits;
    UInt8 clearBits = request->commands[0].clearBits;
    ++_ignoreInterrupts;
    writeCommandPort(kCP_GetCommandByte);
    UInt8 oldCommandByte = readDataPort();
    --_ignoreInterrupts;
    UInt8 newCommandByte = (oldCommandByte | setBits) & ~clearBits;
    if (oldCommandByte != newCommandByte)
    {
        writeCommandPort(kCP_SetCommandByte);
        writeDataPort(newCommandByte);
    }
    request->commands[0].oldBits = oldCommandByte;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

bool ApplePS2Controller::submitRequest(PS2Request * request)
{
  assert(request->port == kPS2KbdIdx);

  IOLockLock(_requestQueueLock);
  queue_enter(&_requestQueue, request, PS2Request *, chain);
  IOLockUnlock(_requestQueueLock);

  _interruptSourceQueue->interruptOccurred(0, 0, 0);
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::submitRequestAndBlock(PS2Request * request)
{
    assert(request->port == kPS2KbdIdx);
    _cmdGate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &ApplePS2Controller::submitRequestAndBlockGated), request);
}

void ApplePS2Controller::submitRequestAndBlockGated(PS2Request* request)
{
    processRequestQueue(0, 0);
    processRequest(request);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

PS2InterruptResult ApplePS2Controller::_dispatchDriverInterrupt(UInt8 data)
{
    if (_interruptInstalledKeyboard)
        return _devices[kPS2KbdIdx]->interruptAction(data);
    return kPS2IR_packetBuffering;
}

void ApplePS2Controller::dispatchDriverInterrupt(UInt8 data)
{
    if (kPS2IR_packetReady == _dispatchDriverInterrupt(data))
        _devices[kPS2KbdIdx]->packetActionInterrupt();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::processRequest(PS2Request * request)
{
  UInt8         byte;
  bool          failed = false;
  unsigned      index;

  if (_hardwareOffline)
  {
    failed = true;
    index  = 0;
    goto hardware_offline;
  }

  ++_ignoreInterrupts;

  for (index = 0; index < request->commandsCount; index++)
  {
    switch (request->commands[index].command)
    {
      case kPS2C_ReadDataPort:
        request->commands[index].inOrOut = readDataPort();
        break;

      case kPS2C_ReadDataPortAndCompare:
#if OUT_OF_ORDER_DATA_CORRECTION_FEATURE
        byte = readDataPort(request->commands[index].inOrOut);
#else
        byte = readDataPort();
#endif
        failed = (byte != request->commands[index].inOrOut);
        request->commands[index].inOrOut = byte;
        break;

      case kPS2C_WriteDataPort:
        writeDataPort(request->commands[index].inOrOut);
        break;

      case kPS2C_SendCommandAndCompareAck:
        writeDataPort(request->commands[index].inOrOut);
#if OUT_OF_ORDER_DATA_CORRECTION_FEATURE
        byte = readDataPort(kSC_Acknowledge);
#else
        byte = readDataPort();
#endif
        failed = (byte != kSC_Acknowledge);
        break;

      case kPS2C_FlushDataPort:
        request->commands[index].inOrOut32 = 0;
        while ( inb(kCommandPort) & kOutputReady )
        {
            ++request->commands[index].inOrOut32;
            IODelay(kDataDelay);
            inb(kDataPort);
            IODelay(kDataDelay);
        }
        break;

      case kPS2C_SleepMS:
        IOSleep(request->commands[index].inOrOut32);
        break;

      case kPS2C_ModifyCommandByte:
        writeCommandPort(kCP_GetCommandByte);
        UInt8 commandByte = readDataPort();
        writeCommandPort(kCP_SetCommandByte);
        writeDataPort((commandByte | request->commands[index].setBits) & ~request->commands[index].clearBits);
        request->commands[index].oldBits = commandByte;
        break;
    }

    if (failed) break;
  }

  --_ignoreInterrupts;

hardware_offline:

  if (failed) request->commandsCount = index;

  if (request->completionTarget != kStackCompletionTarget && request->completionTarget && request->completionAction)
  {
    (*request->completionAction)(request->completionTarget, request->completionParam);
  }
  else
  {
    if (request->completionTarget != kStackCompletionTarget)
      freeRequest(request);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::processRequestQueue(IOInterruptEventSource *, int)
{
  queue_head_t localQueue;

  IOLockLock(_requestQueueLock);

  if (!queue_empty(&_requestQueue))
  {
    queue_assign(&localQueue, &_requestQueue, PS2Request *, chain);
    queue_init(&_requestQueue);
  }
  else queue_init(&localQueue);

  IOLockUnlock(_requestQueueLock);

  while (!queue_empty(&localQueue))
  {
    PS2Request * request;
    queue_remove_first(&localQueue, request, PS2Request *, chain);
    processRequest(request);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

UInt8 ApplePS2Controller::readDataPort()
{
  UInt8  readByte;
  UInt8  status = 0;
  UInt32 timeoutCounter = 20000;    // ~140 ms

  while (1)
  {
    while (timeoutCounter && !((status = inb(kCommandPort)) & kOutputReady))
    {
      timeoutCounter--;
      IODelay(kDataDelay);
    }

    if (timeoutCounter == 0)
    {
      if (!_suppressTimeout)
        IOLog("%s: Timed out on keyboard input stream.\n", getName());
      return 0;
    }

    IODelay(kDataDelay);
    readByte = inb(kDataPort);

    if (_suppressTimeout)
      return readByte;

    if (status & kMouseData)
      continue;    // discard aux-port traffic

    // Any keyboard byte arriving during a blocking command read belongs to the
    // keyboard driver; deliver it rather than treating it as a command response.
    dispatchDriverInterrupt(readByte);
    return readByte;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

#if OUT_OF_ORDER_DATA_CORRECTION_FEATURE

UInt8 ApplePS2Controller::readDataPort(UInt8 expectedByte)
{
  // Second-chance re-ordering: if the first byte after a command is
  // asynchronous key data rather than the expected ACK, hold it and check the
  // next byte. If that matches, dispatch the held key byte and return the ACK.
  UInt8  firstByte     = 0;
  bool   firstByteHeld = false;
  UInt8  readByte;
  UInt8  status;
  UInt32 timeoutCounter = 10000;    // ~70 ms

  while (1)
  {
    while (timeoutCounter && !((status = inb(kCommandPort)) & kOutputReady))
    {
      timeoutCounter--;
      IODelay(kDataDelay);
    }

    if (timeoutCounter == 0)
    {
      if (firstByteHeld) return firstByte;
      IOLog("%s: Timed out on keyboard input stream.\n", getName());
      return 0;
    }

    IODelay(kDataDelay);
    readByte = inb(kDataPort);

    if (status & kMouseData)
      continue;    // discard aux-port traffic

    if (readByte == expectedByte)
    {
      if (!firstByteHeld)
        return readByte;
      if (!_ignoreOutOfOrder)
        dispatchDriverInterrupt(firstByte);
      return readByte;
    }

    if (!firstByteHeld)
    {
      firstByteHeld = true;
      firstByte     = readByte;
    }
    else
    {
      if (!_ignoreOutOfOrder)
        dispatchDriverInterrupt(readByte);
      return firstByte;
    }
  }
}

#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::writeDataPort(UInt8 byte)
{
  while (inb(kCommandPort) & kInputBusy)
      IODelay(kDataDelay);
  IODelay(kDataDelay);
  outb(kDataPort, byte);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::writeCommandPort(UInt8 byte)
{
  while (inb(kCommandPort) & kInputBusy)
      IODelay(kDataDelay);
  IODelay(kDataDelay);
  outb(kCommandPort, byte);
}

// =============================================================================
// Power Management support.
//

IOReturn ApplePS2Controller::setPowerState( unsigned long powerStateOrdinal,
                                            IOService *   policyMaker)
{
  retain();
  if ( thread_call_enter1( _powerChangeThreadCall,
                           (void *) powerStateOrdinal ) == TRUE )
  {
    release();
  }
  return 5000000;  // 5 seconds before acknowledgement timeout
}

void ApplePS2Controller::registerNubCallout( thread_call_param_t param0,
                                             thread_call_param_t param1 )
{
  ApplePS2Controller * me = OSDynamicCast(ApplePS2Controller, (OSObject *) param0);
  if (!me)
    return;

  if (me->_devices[kPS2KbdIdx])
    me->_devices[kPS2KbdIdx]->registerService();
}

void ApplePS2Controller::setPowerStateCallout( thread_call_param_t param0,
                                               thread_call_param_t param1 )
{
  ApplePS2Controller * me = (ApplePS2Controller *) param0;
  assert(me);

  if (me->_workLoop)
  {
    me->_workLoop->runAction( setPowerStateAction, me, param1 );
  }
  me->release();
}

IOReturn ApplePS2Controller::setPowerStateAction( OSObject * target,
                                                  void * arg0, void * arg1,
                                                  void * arg2, void * arg3 )
{
   ApplePS2Controller * me = (ApplePS2Controller *) target;
#ifdef __LP64__
   UInt32 powerState = (UInt32)(UInt64)arg0;
#else
   UInt32 powerState = (UInt32) arg0;
#endif
   me->setPowerStateGated( powerState );
   return kIOReturnSuccess;
}

void ApplePS2Controller::setPowerStateGated( UInt32 powerState )
{
  if ( _currentPowerState != powerState )
  {
    switch ( powerState )
    {
      case kPS2PowerStateSleep:
        ++_ignoreInterrupts;
        setCommandByte(0, kCB_EnableKeyboardIRQ | kCB_EnableMouseIRQ);
        dispatchDriverPowerControl( kPS2C_DisableDevice );
        _hardwareOffline = true;
#if DISABLE_CLOCKS_IRQS_BEFORE_SLEEP
        setCommandByte(kCB_DisableKeyboardClock, 0);
#endif
        break;

      case kPS2PowerStateDoze:
      case kPS2PowerStateNormal:
        if ( _currentPowerState != kPS2PowerStateSleep )
            break;

        if (_wakedelay)
            IOSleep(_wakedelay);

#if FULL_INIT_AFTER_WAKE
        if (_resetControllerFlag & RESET_CONTROLLER_ON_WAKEUP)
            resetController();
#endif
        if (_resetControllerFlag & RESET_CONTROLLER_ON_WAKEUP)
        {
            resetDevices();
            flushDataPort();
        }

        setCommandByte(0, kCB_DisableKeyboardClock | kCB_EnableKeyboardIRQ | kCB_EnableMouseIRQ);
        _hardwareOffline = false;
        dispatchDriverPowerControl( kPS2C_EnableDevice );
        setCommandByte(kCB_EnableKeyboardIRQ | kCB_SystemFlag, 0);
        --_ignoreInterrupts;
        break;

      default:
        IOLog("%s: bad power state %ld\n", getName(), (long)powerState);
        break;
    }
    _currentPowerState = powerState;
  }

  acknowledgeSetPowerState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::dispatchDriverPowerControl( UInt32 whatToDo )
{
    _devices[kPS2KbdIdx]->powerAction(whatToDo);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

void ApplePS2Controller::lock()
{
    assert(_cmdbyteLock);
    IOLockLock(_cmdbyteLock);
}

void ApplePS2Controller::unlock()
{
    assert(_cmdbyteLock);
    IOLockUnlock(_cmdbyteLock);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -

OSDictionary* ApplePS2Controller::makeConfigurationNode(OSDictionary* list, const char* section)
{
    if (!list)
        return NULL;
    return OSDynamicCast(OSDictionary, list->getObject(kDefault));
}
