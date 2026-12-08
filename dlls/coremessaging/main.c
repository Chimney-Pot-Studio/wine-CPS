/* WinRT CoreMessaging Implementation
 *
 * Copyright (C) 2024 Mohamad Al-Jaf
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

#include "initguid.h"
#include "private.h"
#include "dispatcherqueue.h"
#include "async_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(messaging);

struct dispatcher_queue;
struct dispatcher_queue_controller;

struct dispatcher_queue
{
    __x_ABI_CWindows_CSystem_CIDispatcherQueue IDispatcherQueue_iface;
    LONG ref;
    struct dispatcher_queue_controller *controller;
    BOOL shutdown_started;
    CRITICAL_SECTION cs;
};

struct dispatcher_queue_controller
{
    __x_ABI_CWindows_CSystem_CIDispatcherQueueController IDispatcherQueueController_iface;
    LONG ref;
    struct dispatcher_queue *queue;
};

struct dispatcher_queue_controller_statics
{
    IActivationFactory IActivationFactory_iface;
    __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics IDispatcherQueueControllerStatics_iface;
    LONG ref;
};

static inline struct dispatcher_queue *impl_from_IDispatcherQueue( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface )
{
    return CONTAINING_RECORD( iface, struct dispatcher_queue, IDispatcherQueue_iface );
}

static inline struct dispatcher_queue_controller *impl_from_IDispatcherQueueController( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface )
{
    return CONTAINING_RECORD( iface, struct dispatcher_queue_controller, IDispatcherQueueController_iface );
}

static inline struct dispatcher_queue_controller_statics *impl_from_dispatcher_queue_controller_statics( IActivationFactory *iface )
{
    return CONTAINING_RECORD( iface, struct dispatcher_queue_controller_statics, IActivationFactory_iface );
}

/* Forward declarations - all functions */
static HRESULT WINAPI factory_QueryInterface( IActivationFactory *iface, REFIID iid, void **out );
static ULONG WINAPI factory_AddRef( IActivationFactory *iface );
static ULONG WINAPI factory_Release( IActivationFactory *iface );
static HRESULT WINAPI factory_GetIids( IActivationFactory *iface, ULONG *iid_count, IID **iids );
static HRESULT WINAPI factory_GetRuntimeClassName( IActivationFactory *iface, HSTRING *class_name );
static HRESULT WINAPI factory_GetTrustLevel( IActivationFactory *iface, TrustLevel *trust_level );
static HRESULT WINAPI factory_ActivateInstance( IActivationFactory *iface, IInspectable **instance );

static HRESULT WINAPI dispatcher_queue_controller_statics_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, REFIID iid, void **out );
static ULONG WINAPI dispatcher_queue_controller_statics_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface );
static ULONG WINAPI dispatcher_queue_controller_statics_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface );
static HRESULT WINAPI dispatcher_queue_controller_statics_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, ULONG *iid_count, IID **iids );
static HRESULT WINAPI dispatcher_queue_controller_statics_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, HSTRING *class_name );
static HRESULT WINAPI dispatcher_queue_controller_statics_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, TrustLevel *trust_level );
static HRESULT WINAPI dispatcher_queue_controller_statics_CreateOnDedicatedThread( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueController **result );

static HRESULT WINAPI dispatcher_queue_controller_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, REFIID iid, void **out );
static ULONG WINAPI dispatcher_queue_controller_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface );
static ULONG WINAPI dispatcher_queue_controller_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface );
static HRESULT WINAPI dispatcher_queue_controller_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, ULONG *iid_count, IID **iids );
static HRESULT WINAPI dispatcher_queue_controller_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, HSTRING *class_name );
static HRESULT WINAPI dispatcher_queue_controller_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, TrustLevel *trust_level );
static HRESULT WINAPI dispatcher_queue_controller_get_DispatcherQueue( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueue **value );
static HRESULT WINAPI dispatcher_queue_controller_ShutdownQueueAsync( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, __x_ABI_CWindows_CFoundation_CIAsyncAction **operation );

static HRESULT WINAPI dispatcher_queue_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, REFIID iid, void **out );
static ULONG WINAPI dispatcher_queue_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface );
static ULONG WINAPI dispatcher_queue_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface );
static HRESULT WINAPI dispatcher_queue_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, ULONG *iid_count, IID **iids );
static HRESULT WINAPI dispatcher_queue_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, HSTRING *class_name );
static HRESULT WINAPI dispatcher_queue_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, TrustLevel *trust_level );
static HRESULT WINAPI dispatcher_queue_CreateTimer( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueTimer **timer );
static HRESULT WINAPI dispatcher_queue_TryEnqueue( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueHandler *handler, BOOLEAN *result );
static HRESULT WINAPI dispatcher_queue_TryEnqueueWithPriority( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CDispatcherQueuePriority priority, __x_ABI_CWindows_CSystem_CIDispatcherQueueHandler *handler, BOOLEAN *result );
static HRESULT WINAPI dispatcher_queue_add_ShutdownStarting( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_Windows__CSystem__CDispatcherQueueShutdownStartingEventArgs *handler, EventRegistrationToken *token );
static HRESULT WINAPI dispatcher_queue_remove_ShutdownStarting( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, EventRegistrationToken token );
static HRESULT WINAPI dispatcher_queue_add_ShutdownCompleted( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_IInspectable *handler, EventRegistrationToken *token );
static HRESULT WINAPI dispatcher_queue_remove_ShutdownCompleted( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, EventRegistrationToken token );

static HRESULT shutdown_queue_async( IUnknown *invoker, IUnknown *param, PROPVARIANT *result, BOOL called_async );

/* vtbl forward declarations */
extern const __x_ABI_CWindows_CSystem_CIDispatcherQueueVtbl dispatcher_queue_vtbl;
extern const __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerVtbl dispatcher_queue_controller_vtbl;

HRESULT async_action_create( IUnknown *invoker, async_operation_callback callback, IAsyncAction **out )
{
    if (!out) return E_POINTER;
    *out = NULL;
    return E_NOTIMPL;
}

/* IActivationFactory */
static const struct IActivationFactoryVtbl factory_vtbl =
{
    factory_QueryInterface,
    factory_AddRef,
    factory_Release,
    factory_GetIids,
    factory_GetRuntimeClassName,
    factory_GetTrustLevel,
    factory_ActivateInstance,
};

static HRESULT WINAPI factory_QueryInterface( IActivationFactory *iface, REFIID iid, void **out )
{
    struct dispatcher_queue_controller_statics *impl = impl_from_dispatcher_queue_controller_statics( iface );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IActivationFactory ))
    {
        *out = &impl->IActivationFactory_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    if (IsEqualGUID( iid, &IID_IDispatcherQueueControllerStatics ))
    {
        *out = &impl->IDispatcherQueueControllerStatics_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI factory_AddRef( IActivationFactory *iface )
{
    struct dispatcher_queue_controller_statics *impl = impl_from_dispatcher_queue_controller_statics( iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI factory_Release( IActivationFactory *iface )
{
    struct dispatcher_queue_controller_statics *impl = impl_from_dispatcher_queue_controller_statics( iface );
    return InterlockedDecrement( &impl->ref );
}

static HRESULT WINAPI factory_GetIids( IActivationFactory *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_GetRuntimeClassName( IActivationFactory *iface, HSTRING *class_name )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_GetTrustLevel( IActivationFactory *iface, TrustLevel *trust_level )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_ActivateInstance( IActivationFactory *iface, IInspectable **instance )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

/* IDispatcherQueueControllerStatics implementations follow after vtbls */

/* vtbl definitions - placed here so functions that use them can be defined before */
const __x_ABI_CWindows_CSystem_CIDispatcherQueueVtbl dispatcher_queue_vtbl =
{
    dispatcher_queue_QueryInterface,
    dispatcher_queue_AddRef,
    dispatcher_queue_Release,
    dispatcher_queue_GetIids,
    dispatcher_queue_GetRuntimeClassName,
    dispatcher_queue_GetTrustLevel,
    dispatcher_queue_CreateTimer,
    dispatcher_queue_TryEnqueue,
    dispatcher_queue_TryEnqueueWithPriority,
    dispatcher_queue_add_ShutdownStarting,
    dispatcher_queue_remove_ShutdownStarting,
    dispatcher_queue_add_ShutdownCompleted,
    dispatcher_queue_remove_ShutdownCompleted,
};

const __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerVtbl dispatcher_queue_controller_vtbl =
{
    dispatcher_queue_controller_QueryInterface,
    dispatcher_queue_controller_AddRef,
    dispatcher_queue_controller_Release,
    dispatcher_queue_controller_GetIids,
    dispatcher_queue_controller_GetRuntimeClassName,
    dispatcher_queue_controller_GetTrustLevel,
    dispatcher_queue_controller_get_DispatcherQueue,
    dispatcher_queue_controller_ShutdownQueueAsync,
};

/* IDispatcherQueueControllerStatics - now we can implement these */
static HRESULT WINAPI dispatcher_queue_controller_statics_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, REFIID iid, void **out )
{
    struct dispatcher_queue_controller_statics *impl = CONTAINING_RECORD( iface, struct dispatcher_queue_controller_statics, IDispatcherQueueControllerStatics_iface );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IDispatcherQueueControllerStatics ))
    {
        *out = &impl->IDispatcherQueueControllerStatics_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    if (IsEqualGUID( iid, &IID_IActivationFactory ))
    {
        *out = &impl->IActivationFactory_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dispatcher_queue_controller_statics_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface )
{
    struct dispatcher_queue_controller_statics *impl = CONTAINING_RECORD( iface, struct dispatcher_queue_controller_statics, IDispatcherQueueControllerStatics_iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI dispatcher_queue_controller_statics_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface )
{
    struct dispatcher_queue_controller_statics *impl = CONTAINING_RECORD( iface, struct dispatcher_queue_controller_statics, IDispatcherQueueControllerStatics_iface );
    return InterlockedDecrement( &impl->ref );
}

static HRESULT WINAPI dispatcher_queue_controller_statics_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_statics_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, HSTRING *class_name )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_statics_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, TrustLevel *trust_level )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_statics_CreateOnDedicatedThread( __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStatics *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueController **result )
{
    struct dispatcher_queue_controller *controller;
    struct dispatcher_queue *queue;

    if (!result) return E_POINTER;
    *result = NULL;

    queue = calloc( 1, sizeof(*queue) );
    if (!queue) return E_OUTOFMEMORY;

    queue->IDispatcherQueue_iface.lpVtbl = &dispatcher_queue_vtbl;
    InitializeCriticalSection( &queue->cs );
    queue->ref = 1;
    queue->shutdown_started = FALSE;

    controller = calloc( 1, sizeof(*controller) );
    if (!controller)
    {
        DeleteCriticalSection( &queue->cs );
        free( queue );
        return E_OUTOFMEMORY;
    }

    controller->IDispatcherQueueController_iface.lpVtbl = &dispatcher_queue_controller_vtbl;
    controller->ref = 1;
    controller->queue = queue;
    queue->controller = controller;

    *result = &controller->IDispatcherQueueController_iface;
    return S_OK;
}

static const __x_ABI_CWindows_CSystem_CIDispatcherQueueControllerStaticsVtbl dispatcher_queue_controller_statics_vtbl =
{
    dispatcher_queue_controller_statics_QueryInterface,
    dispatcher_queue_controller_statics_AddRef,
    dispatcher_queue_controller_statics_Release,
    dispatcher_queue_controller_statics_GetIids,
    dispatcher_queue_controller_statics_GetRuntimeClassName,
    dispatcher_queue_controller_statics_GetTrustLevel,
    dispatcher_queue_controller_statics_CreateOnDedicatedThread,
};

static struct dispatcher_queue_controller_statics dispatcher_queue_controller_statics =
{
    {&factory_vtbl},
    {&dispatcher_queue_controller_statics_vtbl},
    1,
};

static IActivationFactory *dispatcher_queue_controller_factory = &dispatcher_queue_controller_statics.IActivationFactory_iface;

/* IDispatcherQueueController implementations */
static HRESULT WINAPI dispatcher_queue_controller_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, REFIID iid, void **out )
{
    struct dispatcher_queue_controller *impl = impl_from_IDispatcherQueueController( iface );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IDispatcherQueueController ))
    {
        *out = &impl->IDispatcherQueueController_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dispatcher_queue_controller_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface )
{
    struct dispatcher_queue_controller *impl = impl_from_IDispatcherQueueController( iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI dispatcher_queue_controller_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface )
{
    struct dispatcher_queue_controller *impl = impl_from_IDispatcherQueueController( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );

    if (!ref)
    {
        if (impl->queue)
        {
            impl->queue->controller = NULL;
        }
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dispatcher_queue_controller_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, HSTRING *class_name )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, TrustLevel *trust_level )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_controller_get_DispatcherQueue( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueue **value )
{
    struct dispatcher_queue_controller *impl = impl_from_IDispatcherQueueController( iface );

    if (!value) return E_POINTER;

    if (impl->queue)
    {
        IInspectable_AddRef( (IInspectable*)&impl->queue->IDispatcherQueue_iface );
        *value = &impl->queue->IDispatcherQueue_iface;
        return S_OK;
    }

    *value = NULL;
    return E_FAIL;
}

static HRESULT shutdown_queue_async( IUnknown *invoker, IUnknown *param, PROPVARIANT *result, BOOL called_async )
{
    if (!called_async) return STATUS_PENDING;
    return S_OK;
}

static HRESULT WINAPI dispatcher_queue_controller_ShutdownQueueAsync( __x_ABI_CWindows_CSystem_CIDispatcherQueueController *iface, __x_ABI_CWindows_CFoundation_CIAsyncAction **operation )
{
    struct dispatcher_queue_controller *impl = impl_from_IDispatcherQueueController( iface );

    if (!operation) return E_POINTER;

    *operation = NULL;
    if (impl->queue)
    {
        EnterCriticalSection( &impl->queue->cs );
        impl->queue->shutdown_started = TRUE;
        LeaveCriticalSection( &impl->queue->cs );
    }

    return async_action_create( NULL, shutdown_queue_async, operation );
}

/* IDispatcherQueue implementations */
static HRESULT WINAPI dispatcher_queue_QueryInterface( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, REFIID iid, void **out )
{
    struct dispatcher_queue *impl = impl_from_IDispatcherQueue( iface );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IDispatcherQueue ))
    {
        *out = &impl->IDispatcherQueue_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dispatcher_queue_AddRef( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface )
{
    struct dispatcher_queue *impl = impl_from_IDispatcherQueue( iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI dispatcher_queue_Release( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface )
{
    struct dispatcher_queue *impl = impl_from_IDispatcherQueue( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );

    if (!ref)
    {
        if (impl->controller)
        {
            __x_ABI_CWindows_CSystem_CIDispatcherQueueController_Release( &impl->controller->IDispatcherQueueController_iface );
        }
        DeleteCriticalSection( &impl->cs );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dispatcher_queue_GetIids( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_GetRuntimeClassName( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, HSTRING *class_name )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_GetTrustLevel( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, TrustLevel *trust_level )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_CreateTimer( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueTimer **timer )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_TryEnqueue( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CIDispatcherQueueHandler *handler, BOOLEAN *result )
{
    struct dispatcher_queue *impl = impl_from_IDispatcherQueue( iface );

    EnterCriticalSection( &impl->cs );
    if (impl->shutdown_started)
    {
        LeaveCriticalSection( &impl->cs );
        if (result) *result = FALSE;
        return HRESULT_FROM_WIN32( ERROR_CANCELLED );
    }
    LeaveCriticalSection( &impl->cs );

    if (result) *result = TRUE;
    return S_OK;
}

static HRESULT WINAPI dispatcher_queue_TryEnqueueWithPriority( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __x_ABI_CWindows_CSystem_CDispatcherQueuePriority priority, __x_ABI_CWindows_CSystem_CIDispatcherQueueHandler *handler, BOOLEAN *result )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_add_ShutdownStarting( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_Windows__CSystem__CDispatcherQueueShutdownStartingEventArgs *handler, EventRegistrationToken *token )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_remove_ShutdownStarting( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, EventRegistrationToken token )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_add_ShutdownCompleted( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_IInspectable *handler, EventRegistrationToken *token )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

static HRESULT WINAPI dispatcher_queue_remove_ShutdownCompleted( __x_ABI_CWindows_CSystem_CIDispatcherQueue *iface, EventRegistrationToken token )
{
    FIXME( "stub.\n" );
    return E_NOTIMPL;
}

/* DllGetActivationFactory */
HRESULT WINAPI DllGetActivationFactory( HSTRING classid, IActivationFactory **factory )
{
    const WCHAR *buffer = WindowsGetStringRawBuffer( classid, NULL );

    *factory = NULL;

    if (!wcscmp( buffer, RuntimeClass_Windows_System_DispatcherQueueController ))
        *factory = dispatcher_queue_controller_factory;

    if (*factory) return S_OK;
    return CLASS_E_CLASSNOTAVAILABLE;
}

/* CreateDispatcherQueueController - exported function
 * Note: The Windows header expects options by value, but we handle both for flexibility
 */
HRESULT WINAPI CreateDispatcherQueueController( DispatcherQueueOptions options, PDISPATCHERQUEUECONTROLLER *queue_controller )
{
    struct dispatcher_queue_controller *impl;
    struct dispatcher_queue *queue;

    if (!queue_controller) return E_INVALIDARG;
    *queue_controller = NULL;

    if (options.dwSize < sizeof(DispatcherQueueOptions)) return E_INVALIDARG;

    queue = calloc( 1, sizeof(*queue) );
    if (!queue) return E_OUTOFMEMORY;

    queue->IDispatcherQueue_iface.lpVtbl = &dispatcher_queue_vtbl;
    InitializeCriticalSection( &queue->cs );
    queue->ref = 1;
    queue->shutdown_started = FALSE;

    impl = calloc( 1, sizeof(*impl) );
    if (!impl)
    {
        DeleteCriticalSection( &queue->cs );
        free( queue );
        return E_OUTOFMEMORY;
    }

    impl->IDispatcherQueueController_iface.lpVtbl = &dispatcher_queue_controller_vtbl;
    impl->ref = 1;
    impl->queue = queue;
    queue->controller = impl;

    *queue_controller = &impl->IDispatcherQueueController_iface;
    return S_OK;
}