/*
 * Copyright (c) 2005 Apple Computer, Inc. All rights reserved.
 *
 * @APPLE_LICENSE_HEADER_START@
 *
 * This file contains Original Code and/or Modifications of Original Code
 * as defined in and that are subject to the Apple Public Source License
 * Version 2.0 (the 'License'). You may not use this file except in compliance
 * with the License. Please obtain a copy of the License at
 * http://www.opensource.apple.com/apsl/ and read it before using this file.
 *
 * The Original Code and all software distributed under the License are
 * distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
 * EXPRESS OR IMPLIED, AND APPLE HEREBY DISCLAIMS ALL SUCH WARRANTIES,
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR NON-INFRINGEMENT.
 * Please see the License for the specific language governing rights and
 * limitations under the License.
 *
 * @APPLE_LICENSE_HEADER_END@
 */

#include "AppleACPIPS2Nub.h"

static IOPMPowerState myTwoStates[2] = {
    {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0}
};

OSDefineMetaClassAndStructors(AppleACPIPS2Nub, IOPlatformDevice);

bool AppleACPIPS2Nub::start(IOService *provider)
{
    if (!super::start(provider))
        return false;

    m_interruptControllers = OSArray::withCapacity(1);
    m_interruptSpecifiers = OSArray::withCapacity(1);
    if (m_interruptControllers == NULL || m_interruptSpecifiers == NULL)
        return false;

    mergeInterruptProperties(provider, LEGACY_KEYBOARD_IRQ);

    PMinit();
    registerPowerDriver(this, myTwoStates, 2);
    provider->joinPMtree(this);

    if (m_interruptControllers->getCount() != 0 && m_interruptSpecifiers->getCount() != 0)
    {
        setProperty(gIOInterruptControllersKey, m_interruptControllers);
        setProperty(gIOInterruptSpecifiersKey, m_interruptSpecifiers);
    }

    m_interruptControllers->release();
    m_interruptControllers = NULL;
    m_interruptSpecifiers->release();
    m_interruptSpecifiers = NULL;

    setName("ps2controller");

    // With ApplePS2Controller merged into this kext, a synchronous registerService()
    // here re-enters ApplePS2Controller::start() inside AppleACPIPS2Nub::start(),
    // stalling the IOKit match chain and blocking VoodooGPIOIceLakeLP during boot.
    // Defer until start() has returned.
    _serviceRegisterThreadCall = thread_call_allocate(registerServiceCallout, this);
    if (!_serviceRegisterThreadCall)
        return false;
    thread_call_enter(_serviceRegisterThreadCall);
    return true;
}

void AppleACPIPS2Nub::stop(IOService *provider)
{
    if (_serviceRegisterThreadCall)
    {
        thread_call_cancel_wait(_serviceRegisterThreadCall);
        thread_call_free(_serviceRegisterThreadCall);
        _serviceRegisterThreadCall = 0;
    }

    PMstop();
    return super::stop(provider);
}

void AppleACPIPS2Nub::registerServiceCallout(thread_call_param_t param0,
                                             thread_call_param_t param1)
{
    AppleACPIPS2Nub *me = OSDynamicCast(AppleACPIPS2Nub, (OSObject *) param0);
    if (me)
        me->registerService();
}

void AppleACPIPS2Nub::mergeInterruptProperties(IOService *pnpProvider, long)
{
    OSArray *controllers = OSDynamicCast(OSArray, pnpProvider->getProperty(gIOInterruptControllersKey));
    OSArray *specifiers = OSDynamicCast(OSArray, pnpProvider->getProperty(gIOInterruptSpecifiersKey));
    if (controllers == NULL || specifiers == NULL)
        return;
    if (controllers->getCount() == 0 || specifiers->getCount() == 0)
        return;

    m_interruptControllers->setObject(controllers->getObject(0));
    m_interruptSpecifiers->setObject(specifiers->getObject(0));
}

IOReturn AppleACPIPS2Nub::registerInterrupt(int source, OSObject *target, IOInterruptAction handler, void *refCon)
{
    if (source == LEGACY_KEYBOARD_IRQ)
        return super::registerInterrupt(0, target, handler, refCon);
    return kIOReturnBadArgument;
}

IOReturn AppleACPIPS2Nub::unregisterInterrupt(int source)
{
    if (source == LEGACY_KEYBOARD_IRQ)
        return super::unregisterInterrupt(0);
    return kIOReturnBadArgument;
}

IOReturn AppleACPIPS2Nub::getInterruptType(int source, int *interruptType)
{
    if (source == LEGACY_KEYBOARD_IRQ)
        return super::getInterruptType(0, interruptType);
    return kIOReturnBadArgument;
}

IOReturn AppleACPIPS2Nub::enableInterrupt(int source)
{
    if (source == LEGACY_KEYBOARD_IRQ)
        return super::enableInterrupt(0);
    return kIOReturnBadArgument;
}

IOReturn AppleACPIPS2Nub::disableInterrupt(int source)
{
    if (source == LEGACY_KEYBOARD_IRQ)
        return super::disableInterrupt(0);
    return kIOReturnBadArgument;
}

bool AppleACPIPS2Nub::compareName( OSString * name, OSString ** matched ) const
{
    return( this->IORegistryEntry::compareName( name, matched ));
}

IOReturn AppleACPIPS2Nub::getResources( void )
{
    return( kIOReturnSuccess );
}

IOReturn AppleACPIPS2Nub::message( UInt32 type, IOService *provider, void *argument )
{
    IORegistryIterator *i = IORegistryIterator::iterateOver(this, gIOServicePlane, kIORegistryIterateRecursively);
    IORegistryEntry *entry;
    if (i != NULL)
    {
        while ((entry = i->getNextObject()))
        {
            IOService* service = OSDynamicCast(IOService, entry);
            if (service != NULL && service->getProperty(kDeliverNotifications))
                service->message(type, provider, argument);
        }
        i->release();
    }
    return kIOReturnSuccess;
}
