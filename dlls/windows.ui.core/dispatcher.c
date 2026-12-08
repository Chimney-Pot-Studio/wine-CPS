/*
 * Copyright 2024
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "private.h"
#include <stdlib.h>
#include <string.h>

WINE_DEFAULT_DEBUG_CHANNEL(wui);

//=============================================================================
// Global token counter
//=============================================================================
static DWORD g_tokenCounter = 0;

//=============================================================================
// CoreDispatcherEventHandler implementation
//=============================================================================
static CoreDispatcherEventHandler* CoreDispatcherEventHandler_Create(void* callback, CoreDispatcherPriority priority)
{
    CoreDispatcherEventHandler* handler = malloc(sizeof(CoreDispatcherEventHandler));
    if (!handler) return NULL;

    handler->callback = callback;
    handler->priority = priority;
    handler->token.value = ++g_tokenCounter;
    handler->next = NULL;
    return handler;
}

static void CoreDispatcherEventHandler_Destroy(CoreDispatcherEventHandler* handler)
{
    free(handler);
}

//=============================================================================
// CoreDispatcherController implementation
//=============================================================================
static HRESULT WINAPI CoreDispatcherController_QueryInterface(IUnknown* iface, REFIID riid, void** ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown))
    {
        *ppv = iface;
        IUnknown_AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI CoreDispatcherController_AddRef(IUnknown* iface)
{
    CoreDispatcherController* controller = (CoreDispatcherController*)iface;
    return InterlockedIncrement(&controller->refCount);
}

static ULONG WINAPI CoreDispatcherController_Release(IUnknown* iface)
{
    CoreDispatcherController* controller = (CoreDispatcherController*)iface;
    LONG ref = InterlockedDecrement(&controller->refCount);
    if (ref == 0)
    {
        free(controller);
        return 0;
    }
    return ref;
}

static const IUnknownVtbl CoreDispatcherController_vtbl =
{
    CoreDispatcherController_QueryInterface,
    CoreDispatcherController_AddRef,
    CoreDispatcherController_Release
};

static CoreDispatcherController* CoreDispatcherController_Create(CoreDispatcherImpl* dispatcher)
{
    CoreDispatcherController* controller = malloc(sizeof(CoreDispatcherController));
    if (!controller) return NULL;

    controller->lpVtbl = (IUnknownVtbl*)&CoreDispatcherController_vtbl;
    controller->refCount = 1;
    controller->dispatcher = dispatcher;
    return controller;
}

static void CoreDispatcherController_Destroy(CoreDispatcherController* controller)
{
    free(controller);
}

//=============================================================================
// CoreDispatcherImpl implementation (matching spec file signatures exactly)
//=============================================================================
static HRESULT WINAPI CoreDispatcher_QueryInterface(IInspectable* iface, REFIID riid, void** ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IInspectable) ||
        IsEqualIID(riid, &IID_ICoreDispatcher))
    {
        *ppv = iface;
        IUnknown_AddRef((IUnknown*)iface);
        return S_OK;
    }

    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI CoreDispatcher_AddRef(IInspectable* iface)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return InterlockedIncrement(&dispatcher->refCount);
}

static ULONG WINAPI CoreDispatcher_Release(IInspectable* iface)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    LONG ref = InterlockedDecrement(&dispatcher->refCount);
    if (ref == 0)
    {
        CoreDispatcher_Impl_Destroy(dispatcher);
        return 0;
    }
    return ref;
}

static HRESULT WINAPI CoreDispatcher_GetIids(IInspectable* iface, ULONG* iidCount, IID** iids)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_GetRuntimeClassName(IInspectable* iface, HSTRING* className)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_GetTrustLevel(IInspectable* iface, TrustLevel* trustLevel)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_get_HasThreadAccess(ICoreDispatcher* iface, BOOL* value)
{
    *value = CoreDispatcher_HasThreadAccess((CoreDispatcherImpl*)iface);
    return S_OK;
}

static HRESULT WINAPI CoreDispatcher_ProcessEvents(ICoreDispatcher* iface, int options, IAsyncAction** action)
{
    FIXME("processing events with options %d\n", options);
    CoreDispatcher_ProcessEvents_Impl((CoreDispatcherImpl*)iface, options);
    *action = NULL;
    return S_OK;
}

static HRESULT WINAPI CoreDispatcher_RunAsync(ICoreDispatcher* iface, int priority, IUnknown* callback, IAsyncAction** action)
{
    FIXME("stub\n");
    *action = NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_RunIdleAsync(ICoreDispatcher* iface, IUnknown* callback, IAsyncAction** action)
{
    FIXME("stub\n");
    *action = NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_StopProcessEvents(ICoreDispatcher* iface)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_put_Priority(ICoreDispatcher* iface, int priority)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    dispatcher->priority = (CoreDispatcherPriority)priority;
    return S_OK;
}

static HRESULT WINAPI CoreDispatcher_get_Priority(ICoreDispatcher* iface, int* priority)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    *priority = dispatcher->priority;
    return S_OK;
}

static HRESULT WINAPI CoreDispatcher_remove_EventHandler(ICoreDispatcher* iface, EventRegistrationToken token)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreDispatcher_add_EventHandler(ICoreDispatcher* iface, int eventType, void* callback, EventRegistrationToken* token)
{
    FIXME("stub\n");
    *token = (EventRegistrationToken){0};
    return E_NOTIMPL;
}

/* Combined vtable: IUnknown(3) + IInspectable(3) + ICoreDispatcher(4) + ext(5) */
static const CoreDispatcher2Vtbl CoreDispatcher_vtbl =
{
    CoreDispatcher_QueryInterface,
    CoreDispatcher_AddRef,
    CoreDispatcher_Release,
    CoreDispatcher_GetIids,
    CoreDispatcher_GetRuntimeClassName,
    CoreDispatcher_GetTrustLevel,
    CoreDispatcher_get_HasThreadAccess,
    CoreDispatcher_ProcessEvents,
    CoreDispatcher_RunAsync,
    CoreDispatcher_RunIdleAsync,
    CoreDispatcher_StopProcessEvents,
    CoreDispatcher_put_Priority,
    CoreDispatcher_get_Priority,
    CoreDispatcher_remove_EventHandler,
    CoreDispatcher_add_EventHandler
};

HRESULT CoreDispatcher_Impl_Create(CoreDispatcherImpl** ppDispatcher, HWND hwnd, DWORD threadId)
{
    CoreDispatcherImpl* dispatcher = calloc(1, sizeof(CoreDispatcherImpl));
    if (!dispatcher) return E_OUTOFMEMORY;

    dispatcher->lpVtbl = (CoreDispatcher2Vtbl*)&CoreDispatcher_vtbl;
    dispatcher->refCount = 1;
    dispatcher->window = hwnd;
    dispatcher->threadId = threadId;
    dispatcher->priority = CoreDispatcherPriority_Normal;
    dispatcher->hasThreadAccess = TRUE;
    dispatcher->controller = CoreDispatcherController_Create(dispatcher);

    InitializeCriticalSection(&dispatcher->lock);

    dispatcher->eventQueue = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!dispatcher->eventQueue)
    {
        free(dispatcher);
        return E_OUTOFMEMORY;
    }

    *ppDispatcher = dispatcher;
    return S_OK;
}

void CoreDispatcher_Impl_Destroy(CoreDispatcherImpl* dispatcher)
{
    CoreDispatcherEventHandler* handler;
    if (!dispatcher) return;

    if (dispatcher->eventQueue)
        CloseHandle(dispatcher->eventQueue);

    handler = dispatcher->eventHandlers;
    while (handler)
    {
        CoreDispatcherEventHandler* next = handler->next;
        CoreDispatcherEventHandler_Destroy(handler);
        handler = next;
    }

    if (dispatcher->controller)
        CoreDispatcherController_Destroy(dispatcher->controller);

    DeleteCriticalSection(&dispatcher->lock);
    free(dispatcher);
}

void CoreDispatcher_ProcessEvents_Impl(CoreDispatcherImpl* dispatcher, int options)
{
    MSG msg;
    BOOL processed = FALSE;

    if (!dispatcher) return;

    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT) break;

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        processed = TRUE;
    }

    if (!processed && (options == 3)) /* CoreProcessEventsOption_ProcessUntilQuit */
    {
        while (GetMessageW(&msg, NULL, 0, 0))
        {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

BOOL CoreDispatcher_HasThreadAccess(CoreDispatcherImpl* dispatcher)
{
    if (!dispatcher) return FALSE;
    return GetCurrentThreadId() == dispatcher->threadId;
}

void CoreDispatcher_QueueEvent(CoreDispatcherImpl* dispatcher, void* callback, CoreDispatcherPriority priority)
{
    if (!dispatcher) return;

    EnterCriticalSection(&dispatcher->lock);

    if (dispatcher->window)
        PostMessageW(dispatcher->window, WM_USER + 1, (WPARAM)callback, (LPARAM)priority);

    LeaveCriticalSection(&dispatcher->lock);

    if (dispatcher->eventQueue)
        SetEvent(dispatcher->eventQueue);
}

void CoreDispatcher_WakeUp(CoreDispatcherImpl* dispatcher)
{
    if (dispatcher && dispatcher->eventQueue)
        SetEvent(dispatcher->eventQueue);
}