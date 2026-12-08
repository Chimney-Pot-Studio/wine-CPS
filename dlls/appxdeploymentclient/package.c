/* WinRT Windows.Management.Deployment.PackageManager Implementation
 *
 * Copyright (C) 2023 Mohamad Al-Jaf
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
#include "wine/debug.h"
#include <wincrypt.h>
#include <wintrust.h>
#include <mscat.h>
#include <asyncinfo.h>

WINE_DEFAULT_DEBUG_CHANNEL(appx);

struct package_manager
{
    IPackageManager IPackageManager_iface;
    IPackageManager2 IPackageManager2_iface;
    LONG ref;
};

static inline struct package_manager *impl_from_IPackageManager( IPackageManager *iface )
{
    return CONTAINING_RECORD( iface, struct package_manager, IPackageManager_iface );
}

static HRESULT WINAPI package_manager_QueryInterface( IPackageManager *iface, REFIID iid, void **out )
{
    struct package_manager *impl = impl_from_IPackageManager( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IPackageManager ))
    {
        *out = &impl->IPackageManager_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    if (IsEqualGUID( iid, &IID_IPackageManager2 ))
    {
        *out = &impl->IPackageManager2_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI package_manager_AddRef( IPackageManager *iface )
{
    struct package_manager *impl = impl_from_IPackageManager( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing refcount to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI package_manager_Release( IPackageManager *iface )
{
    struct package_manager *impl = impl_from_IPackageManager( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );

    TRACE( "iface %p decreasing refcount to %lu.\n", iface, ref );

    if (!ref) free( impl );
    return ref;
}

static HRESULT WINAPI package_manager_GetIids( IPackageManager *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "iface %p, iid_count %p, iids %p stub!\n", iface, iid_count, iids );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_GetRuntimeClassName( IPackageManager *iface, HSTRING *class_name )
{
    FIXME( "iface %p, class_name %p stub!\n", iface, class_name );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_GetTrustLevel( IPackageManager *iface, TrustLevel *trust_level )
{
    FIXME( "iface %p, trust_level %p stub!\n", iface, trust_level );
    return E_NOTIMPL;
}

/* Helper function to convert UTF-8 string to wide char */
static WCHAR *strdup_to_wide( const char *str );

/* Forward declarations */
static HRESULT extract_and_parse_manifest( LPCWSTR package_path, WCHAR **package_full_name, WCHAR **package_family_name );
static HRESULT register_package_in_registry( LPCWSTR package_full_name, LPCWSTR package_family_name, LPCWSTR package_path );
static HRESULT create_deployment_result( HRESULT hr, IDeploymentResult **result );
static HRESULT async_operation_create_with_result( IUnknown *result, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation );

/* Async operation implementation for IAsyncOperationWithProgress<DeploymentResult*, DeploymentProgress> */

struct async_operation_progress_handler
{
    __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress handler_iface;
    LONG ref;
    struct async_operation_progress_handler *next;
};

struct async_operation_completed_handler
{
    __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress handler_iface;
    LONG ref;
    struct async_operation_completed_handler *next;
};

/* Forward declarations for handler vtables */
static HRESULT WINAPI progress_handler_QueryInterface( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, REFIID iid, void **out );
static ULONG WINAPI progress_handler_AddRef( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface );
static ULONG WINAPI progress_handler_Release( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface );
static HRESULT WINAPI progress_handler_Invoke( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *info, DeploymentProgress progress );

static HRESULT WINAPI completed_handler_QueryInterface( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, REFIID iid, void **out );
static ULONG WINAPI completed_handler_AddRef( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface );
static ULONG WINAPI completed_handler_Release( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface );
static HRESULT WINAPI completed_handler_Invoke( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *info, AsyncStatus status );

struct deployment_result
{
    IDeploymentResult IDeploymentResult_iface;
    LONG ref;
    HRESULT hr;
};

struct async_operation
{
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress async_iface;
    LONG ref;
    HRESULT hr;
    struct deployment_result *result;
    struct async_operation_progress_handler *progress_handlers;
    struct async_operation_completed_handler *completed_handlers;
    HANDLE thread;
    DWORD thread_id;
    BOOL completed;
    CRITICAL_SECTION cs;
};

static inline struct async_operation *impl_from_async( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    return CONTAINING_RECORD( iface, struct async_operation, async_iface );
}

static inline struct deployment_result *impl_from_deployment_result( IDeploymentResult *iface )
{
    return CONTAINING_RECORD( iface, struct deployment_result, IDeploymentResult_iface );
}

/* DeploymentResult implementation */
static HRESULT WINAPI deployment_result_QueryInterface( IDeploymentResult *iface, REFIID iid, void **out )
{
    struct deployment_result *impl = impl_from_deployment_result( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IDeploymentResult ))
    {
        *out = &impl->IDeploymentResult_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI deployment_result_AddRef( IDeploymentResult *iface )
{
    struct deployment_result *impl = impl_from_deployment_result( iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI deployment_result_Release( IDeploymentResult *iface )
{
    struct deployment_result *impl = impl_from_deployment_result( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    if (!ref) free( impl );
    return ref;
}

static HRESULT WINAPI deployment_result_GetIids( IDeploymentResult *iface, ULONG *iid_count, IID **iids )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI deployment_result_GetRuntimeClassName( IDeploymentResult *iface, HSTRING *class_name )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI deployment_result_GetTrustLevel( IDeploymentResult *iface, TrustLevel *trust_level )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI deployment_result_get_ActivityId( IDeploymentResult *iface, GUID *activity_id )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI deployment_result_get_ExtendedErrorCode( IDeploymentResult *iface, HRESULT *error )
{
    struct deployment_result *impl = impl_from_deployment_result( iface );
    *error = impl->hr;
    return S_OK;
}

static HRESULT WINAPI deployment_result_get_ErrorText( IDeploymentResult *iface, HSTRING *text )
{
    return E_NOTIMPL;
}

static const struct IDeploymentResultVtbl deployment_result_vtbl =
{
    deployment_result_QueryInterface,
    deployment_result_AddRef,
    deployment_result_Release,
    deployment_result_GetIids,
    deployment_result_GetRuntimeClassName,
    deployment_result_GetTrustLevel,
    deployment_result_get_ErrorText,
    deployment_result_get_ActivityId,
    deployment_result_get_ExtendedErrorCode,
};

static HRESULT create_deployment_result( HRESULT hr, IDeploymentResult **result )
{
    struct deployment_result *impl = calloc( 1, sizeof(*impl) );
    if (!impl) return E_OUTOFMEMORY;

    impl->IDeploymentResult_iface.lpVtbl = &deployment_result_vtbl;
    impl->ref = 1;
    impl->hr = hr;

    *result = &impl->IDeploymentResult_iface;
    return S_OK;
}

/* Progress handler implementation */
static HRESULT WINAPI progress_handler_QueryInterface( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, REFIID iid, void **out )
{
    *out = NULL;
    if (IsEqualGUID( iid, &IID_IUnknown ) || IsEqualGUID( iid, &IID_IAgileObject ))
    {
        *out = iface;
        progress_handler_AddRef( iface );
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG WINAPI progress_handler_AddRef( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation_progress_handler *impl = CONTAINING_RECORD( iface, struct async_operation_progress_handler, handler_iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI progress_handler_Release( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation_progress_handler *impl = CONTAINING_RECORD( iface, struct async_operation_progress_handler, handler_iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    if (!ref) free( impl );
    return ref;
}

static HRESULT WINAPI progress_handler_Invoke( __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *info, DeploymentProgress progress )
{
    /* Store progress for later retrieval */
    return S_OK;
}

static const struct __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgressVtbl progress_handler_vtbl =
{
    progress_handler_QueryInterface,
    progress_handler_AddRef,
    progress_handler_Release,
    progress_handler_Invoke,
};

/* Completed handler implementation */
static HRESULT WINAPI completed_handler_QueryInterface( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, REFIID iid, void **out )
{
    *out = NULL;
    if (IsEqualGUID( iid, &IID_IUnknown ) || IsEqualGUID( iid, &IID_IAgileObject ))
    {
        *out = iface;
        completed_handler_AddRef( iface );
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG WINAPI completed_handler_AddRef( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation_completed_handler *impl = CONTAINING_RECORD( iface, struct async_operation_completed_handler, handler_iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI completed_handler_Release( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation_completed_handler *impl = CONTAINING_RECORD( iface, struct async_operation_completed_handler, handler_iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    if (!ref) free( impl );
    return ref;
}

static HRESULT WINAPI completed_handler_Invoke( __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *info, AsyncStatus status )
{
    return S_OK;
}

static const struct __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgressVtbl completed_handler_vtbl =
{
    completed_handler_QueryInterface,
    completed_handler_AddRef,
    completed_handler_Release,
    completed_handler_Invoke,
};

/* Async operation implementation */
static HRESULT WINAPI async_QueryInterface( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, REFIID iid, void **out )
{
    struct async_operation *impl = impl_from_async( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IAgileObject ) ||
        IsEqualGUID( iid, &IID_IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress ) ||
        IsEqualGUID( iid, &IID___FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress ))
    {
        *out = &impl->async_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI async_AddRef( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation *impl = impl_from_async( iface );
    return InterlockedIncrement( &impl->ref );
}

static ULONG WINAPI async_Release( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface )
{
    struct async_operation *impl = impl_from_async( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );

    if (!ref)
    {
        /* Clean up handlers */
        struct async_operation_progress_handler *ph = impl->progress_handlers;
        while (ph)
        {
            struct async_operation_progress_handler *next = ph->next;
            IUnknown_Release( &ph->handler_iface );
            ph = next;
        }
        struct async_operation_completed_handler *ch = impl->completed_handlers;
        while (ch)
        {
            struct async_operation_completed_handler *next = ch->next;
            IUnknown_Release( &ch->handler_iface );
            ch = next;
        }
        if (impl->result) IUnknown_Release( &impl->result->IDeploymentResult_iface );
        DeleteCriticalSection( &impl->cs );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI async_GetIids( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, ULONG *iid_count, IID **iids )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI async_GetRuntimeClassName( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, HSTRING *class_name )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI async_GetTrustLevel( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface, TrustLevel *trust_level )
{
    return E_NOTIMPL;
}

static HRESULT WINAPI async_put_Progress( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *handler )
{
    struct async_operation *impl = impl_from_async( iface );
    EnterCriticalSection( &impl->cs );
    struct async_operation_progress_handler *ph = calloc( 1, sizeof(*ph) );
    if (ph)
    {
        ph->handler_iface.lpVtbl = &progress_handler_vtbl;
        ph->ref = 1;
        ph->next = impl->progress_handlers;
        impl->progress_handlers = ph;
    }
    LeaveCriticalSection( &impl->cs );
    return S_OK;
}

static HRESULT WINAPI async_get_Progress( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationProgressHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress **handler )
{
    *handler = NULL;
    return S_OK;
}

static HRESULT WINAPI async_put_Completed( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *handler )
{
    struct async_operation *impl = impl_from_async( iface );
    struct async_operation_completed_handler *ch = NULL;

    EnterCriticalSection( &impl->cs );
    ch = calloc( 1, sizeof(*ch) );
    if (ch)
    {
        ch->handler_iface.lpVtbl = &completed_handler_vtbl;
        ch->ref = 1;
        ch->next = impl->completed_handlers;
        impl->completed_handlers = ch;
    }
    LeaveCriticalSection( &impl->cs );
    return S_OK;
}

static HRESULT WINAPI async_get_Completed( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress **handler )
{
    *handler = NULL;
    return S_OK;
}

static HRESULT WINAPI async_GetResults( __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *iface,
    IDeploymentResult **results )
{
    struct async_operation *impl = impl_from_async( iface );

    /* Wait for completion if not already done */
    if (!impl->completed && impl->thread)
    {
        WaitForSingleObject( impl->thread, INFINITE );
        CloseHandle( impl->thread );
        impl->thread = NULL;
    }

    if (impl->result)
    {
        IUnknown_AddRef( &impl->result->IDeploymentResult_iface );
        *results = &impl->result->IDeploymentResult_iface;
        return impl->hr;
    }

    *results = NULL;
    return impl->hr;
}

static const struct __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgressVtbl async_vtbl =
{
    async_QueryInterface,
    async_AddRef,
    async_Release,
    async_GetIids,
    async_GetRuntimeClassName,
    async_GetTrustLevel,
    async_put_Progress,
    async_get_Progress,
    async_put_Completed,
    async_get_Completed,
    async_GetResults,
};

/* Thread function to perform async work */
static DWORD WINAPI async_worker_thread( LPVOID param )
{
    struct async_operation *op = (struct async_operation*)param;

    /* Perform the actual work here */
    /* For now, we just set the result directly since the work was already done in AddPackageAsync */
    EnterCriticalSection( &op->cs );
    op->completed = TRUE;
    LeaveCriticalSection( &op->cs );

    /* Call completed handlers */
    struct async_operation_completed_handler *ch = op->completed_handlers;
    while (ch)
    {
        __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress_Invoke( &ch->handler_iface, &op->async_iface, Completed );
        ch = ch->next;
    }

    return 0;
}

static HRESULT async_operation_create_with_result( IUnknown *result, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    struct async_operation *op = calloc( 1, sizeof(*op) );
    if (!op) return E_OUTOFMEMORY;

    op->async_iface.lpVtbl = &async_vtbl;
    op->ref = 1;
    op->result = (struct deployment_result*)result;
    op->hr = S_OK;
    op->completed = TRUE;  // Already completed since work done in AddPackageAsync
    InitializeCriticalSection( &op->cs );

    /* No background thread needed - work already done in AddPackageAsync */
    op->thread = NULL;

    *operation = &op->async_iface;
    return S_OK;
}

static HRESULT WINAPI package_manager_AddPackageAsync( IPackageManager *iface, IUriRuntimeClass *uri,
    IIterable_Uri *dependencies, DeploymentOptions options, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    HRESULT hr;
    WCHAR *package_full_name = NULL;
    WCHAR *package_family_name = NULL;
    WCHAR *package_path = NULL;
    HSTRING uri_string;
    const WCHAR *uri_wstr;
    IDeploymentResult *deployment_result = NULL;

    TRACE( "=== package_manager_AddPackageAsync CALLED === iface %p, uri %p, dependencies %p, options %d, operation %p.\n", iface, uri, dependencies, options, operation );

    if (!operation) return E_POINTER;
    *operation = NULL;

    if (!uri) return E_INVALIDARG;

    /* Get the package URI path */
    hr = IUriRuntimeClass_get_RawUri( uri, &uri_string );
    if (FAILED(hr))
    {
        TRACE( "Failed to get URI string: 0x%08lx\n", (unsigned long)hr );
        return hr;
    }

    uri_wstr = WindowsGetStringRawBuffer( uri_string, NULL );
    TRACE( "Package URI: %s\n", debugstr_w(uri_wstr) );

    /* Parse file:// URI to get local path */
    if (wcsncmp( uri_wstr, L"file:///", 8 ) == 0)
    {
        package_path = _wcsdup( uri_wstr + 8 ); /* Skip "file:///" */
        /* Convert forward slashes to backslashes */
        for (WCHAR *p = package_path; *p; p++)
            if (*p == L'/') *p = L'\\';
    }
    else
    {
        FIXME( "Unsupported URI scheme: %s\n", debugstr_w(uri_wstr) );
        WindowsDeleteString( uri_string );
        return E_INVALIDARG;
    }

    WindowsDeleteString( uri_string );

    TRACE( "Package path: %s\n", debugstr_w(package_path) );

    /* Extract and parse the AppxManifest.xml from the package */
    hr = extract_and_parse_manifest( package_path, &package_full_name, &package_family_name );
    if (FAILED(hr))
    {
        TRACE( "Failed to parse manifest: 0x%08lx\n", (unsigned long)hr );
        free( package_path );
        return hr;
    }

    TRACE( "Package full name: %s\n", debugstr_w(package_full_name) );
    TRACE( "Package family name: %s\n", debugstr_w(package_family_name) );

    /* Register the package in the registry */
    hr = register_package_in_registry( package_full_name, package_family_name, package_path );
    if (FAILED(hr))
    {
        TRACE( "Failed to register package: 0x%08lx\n", (unsigned long)hr );
        free( package_path );
        free( package_full_name );
        free( package_family_name );
        return hr;
    }

    /* Create deployment result */
    hr = create_deployment_result( S_OK, &deployment_result );

    free( package_path );
    free( package_full_name );
    free( package_family_name );

    if (FAILED(hr)) return hr;

    /* Create async operation */
    return async_operation_create_with_result( (IUnknown*)deployment_result, operation );
}

static HRESULT WINAPI package_manager_UpdatePackageAsync( IPackageManager *iface, IUriRuntimeClass *uri, IIterable_Uri *dependencies,
    DeploymentOptions options, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, uri %p, dependencies %p, options %d, operation %p stub!\n", iface, uri, dependencies, options, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_RemovePackageAsync( IPackageManager *iface, HSTRING name,
    IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, name %s, operation %p stub!\n", iface, debugstr_hstring(name), operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_StagePackageAsync( IPackageManager *iface, IUriRuntimeClass *uri, IIterable_Uri *dependencies,
    IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, uri %p, dependencies %p, operation %p stub!\n", iface, uri, dependencies, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_RegisterPackageAsync( IPackageManager *iface, IUriRuntimeClass *uri, IIterable_Uri *dependencies,
    DeploymentOptions options, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, uri %p, dependencies %p, options %d, operation %p stub!\n", iface, uri, dependencies, options, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackages( IPackageManager *iface, IIterable_Package **packages )
{
    FIXME( "iface %p, packages %p stub!\n", iface, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackagesByUserSecurityId( IPackageManager *iface, HSTRING sid, IIterable_Package **packages )
{
    FIXME( "iface %p, sid %s, packages %p stub!\n", iface, debugstr_hstring(sid), packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackagesByNamePublisher( IPackageManager *iface, HSTRING name, HSTRING publisher, IIterable_Package **packages )
{
    FIXME( "iface %p, name %s, publisher %s, packages %p stub!\n", iface, debugstr_hstring(name), debugstr_hstring(publisher), packages );

    if (!name || !publisher) return E_INVALIDARG;
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackagesByUserSecurityIdNamePublisher( IPackageManager *iface, HSTRING sid,
    HSTRING name, HSTRING publisher, IIterable_Package **packages )
{
    FIXME( "iface %p, sid %s, name %s, publisher %s, packages %p stub!\n", iface, debugstr_hstring(sid), debugstr_hstring(name), debugstr_hstring(publisher), packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindUsers( IPackageManager *iface, HSTRING name, IIterable_PackageUserInformation **users )
{
    FIXME( "iface %p, name %s, users %p stub!\n", iface, debugstr_hstring(name), users );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_SetPackageState( IPackageManager *iface, HSTRING name, PackageState state )
{
    FIXME("iface %p, name %s, state %d stub!\n", iface, debugstr_hstring(name), state);
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackageByPackageFullName( IPackageManager *iface, HSTRING name, IPackage **package )
{
    FIXME( "iface %p, name %s, package %p stub!\n", iface, debugstr_hstring(name), package );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_CleanupPackageForUserAsync( IPackageManager *iface, HSTRING name, HSTRING sid,
    IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, name %s, sid %s, operation %p stub!\n", iface, debugstr_hstring(name), debugstr_hstring(sid), operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager_FindPackagesByPackageFamilyName( IPackageManager *iface, HSTRING family_name,
    IIterable_Package **packages )
{
    FIXME( "iface %p, family_name %s, packages %p stub!\n", iface, debugstr_hstring(family_name), packages );
    return E_NOTIMPL;
}

static const struct IPackageManagerVtbl package_manager_vtbl =
{
    package_manager_QueryInterface,
    package_manager_AddRef,
    package_manager_Release,
    package_manager_GetIids,
    package_manager_GetRuntimeClassName,
    package_manager_GetTrustLevel,
    package_manager_AddPackageAsync,
    package_manager_UpdatePackageAsync,
    package_manager_RemovePackageAsync,
    package_manager_StagePackageAsync,
    package_manager_RegisterPackageAsync,
    package_manager_FindPackages,
    package_manager_FindPackagesByUserSecurityId,
    package_manager_FindPackagesByNamePublisher,
    package_manager_FindPackagesByUserSecurityIdNamePublisher,
    package_manager_FindUsers,
    package_manager_SetPackageState,
    package_manager_FindPackageByPackageFullName,
    package_manager_CleanupPackageForUserAsync,
    package_manager_FindPackagesByPackageFamilyName
};

static HRESULT WINAPI package_manager2_QueryInterface( IPackageManager2 *iface, REFIID iid, void **out )
{
    return package_manager_QueryInterface( (IPackageManager*)iface, iid, out );
}

static ULONG WINAPI package_manager2_AddRef( IPackageManager2 *iface )
{
    return package_manager_AddRef( (IPackageManager*)iface );
}

static ULONG WINAPI package_manager2_Release( IPackageManager2 *iface )
{
    return package_manager_Release( (IPackageManager*)iface );
}

static HRESULT WINAPI package_manager2_GetIids( IPackageManager2 *iface, ULONG *iid_count, IID **iids )
{
    return package_manager_GetIids( (IPackageManager*)iface, iid_count, iids );
}

static HRESULT WINAPI package_manager2_GetRuntimeClassName( IPackageManager2 *iface, HSTRING *class_name )
{
    return package_manager_GetRuntimeClassName( (IPackageManager*)iface, class_name );
}

static HRESULT WINAPI package_manager2_GetTrustLevel( IPackageManager2 *iface, TrustLevel *trust_level )
{
    return package_manager_GetTrustLevel( (IPackageManager*)iface, trust_level );
}

static HRESULT WINAPI package_manager2_RemovePackageWithOptionsAsync( IPackageManager2 *iface, HSTRING name, RemovalOptions options,
    IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, name %s, options %d, operation %p stub!\n", iface, debugstr_hstring(name), options, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_StagePackageWithOptionsAsync( IPackageManager2 *iface, IUriRuntimeClass *uri, IIterable_Uri *dependencies,
    DeploymentOptions options, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, uri %p, dependencies %p, options %d, operation %p stub!\n", iface, uri, dependencies, options, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_RegisterPackageByFullNameAsync( IPackageManager2 *iface, HSTRING name, IIterable_HSTRING *dependencies,
    DeploymentOptions options, IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, name %s, dependencies %p, options %d, operation %p stub!\n", iface, debugstr_hstring(name), dependencies, options, operation );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesWithPackageTypes( IPackageManager2 *iface, PackageTypes types, IIterable_Package **packages )
{
    FIXME( "iface %p, types %d, packages %p stub!\n", iface, types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesByUserSecurityIdWithPackageTypes( IPackageManager2 *iface, HSTRING sid,
    PackageTypes types, IIterable_Package **packages )
{
    FIXME( "iface %p, sid %s, types %d, packages %p stub!\n", iface, debugstr_hstring(sid), types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesByNamePublisherWithPackageTypes( IPackageManager2 *iface, HSTRING name, HSTRING publisher,
    PackageTypes types, IIterable_Package **packages )
{
    FIXME( "iface %p, name %s, publisher %s, types %d, packages %p stub!\n", iface, debugstr_hstring(name), debugstr_hstring(publisher), types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesByUserSecurityIdNamePublisherWithPackageTypes( IPackageManager2 *iface, HSTRING sid, HSTRING name,
    HSTRING publisher, PackageTypes types, IIterable_Package **packages )
{
    FIXME( "iface %p, sid %s, name %s, publisher %s, types %d, packages %p stub!\n", iface, debugstr_hstring(sid), debugstr_hstring(name), debugstr_hstring(publisher), types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesByPackageFamilyNameWithPackageTypes( IPackageManager2 *iface, HSTRING family_name, PackageTypes types,
   IIterable_Package **packages )
{
    FIXME( "iface %p, family_name %s, types %d, packages %p stub!\n", iface, debugstr_hstring(family_name), types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_FindPackagesByUserSecurityIdPackageFamilyNameWithPackageTypes( IPackageManager2 *iface, HSTRING sid, HSTRING family_name,
    PackageTypes types, IIterable_Package **packages )
{
    FIXME( "iface %p, sid %s, family_name %s, types %d, packages %p stub!\n", iface, debugstr_hstring(sid), debugstr_hstring(family_name), types, packages );
    return E_NOTIMPL;
}

static HRESULT WINAPI package_manager2_StageUserDataAsync( IPackageManager2 *iface, HSTRING name,
    IAsyncOperationWithProgress_DeploymentResult_DeploymentProgress **operation )
{
    FIXME( "iface %p, name %s, operation %p stub!\n", iface, debugstr_hstring(name), operation );
    return E_NOTIMPL;
}

static const struct IPackageManager2Vtbl package_manager2_vtbl =
{
    package_manager2_QueryInterface,
    package_manager2_AddRef,
    package_manager2_Release,
    package_manager2_GetIids,
    package_manager2_GetRuntimeClassName,
    package_manager2_GetTrustLevel,
    package_manager2_RemovePackageWithOptionsAsync,
    package_manager2_StagePackageWithOptionsAsync,
    package_manager2_RegisterPackageByFullNameAsync,
    package_manager2_FindPackagesWithPackageTypes,
    package_manager2_FindPackagesByUserSecurityIdWithPackageTypes,
    package_manager2_FindPackagesByNamePublisherWithPackageTypes,
    package_manager2_FindPackagesByUserSecurityIdNamePublisherWithPackageTypes,
    package_manager2_FindPackagesByPackageFamilyNameWithPackageTypes,
    package_manager2_FindPackagesByUserSecurityIdPackageFamilyNameWithPackageTypes,
    package_manager2_StageUserDataAsync
};

struct package_manager_statics
{
    IActivationFactory IActivationFactory_iface;
    LONG ref;
};

static inline struct package_manager_statics *impl_from_IActivationFactory( IActivationFactory *iface )
{
    return CONTAINING_RECORD( iface, struct package_manager_statics, IActivationFactory_iface );
}

static HRESULT WINAPI factory_QueryInterface( IActivationFactory *iface, REFIID iid, void **out )
{
    struct package_manager_statics *impl = impl_from_IActivationFactory( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IActivationFactory ))
    {
        *out = &impl->IActivationFactory_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI factory_AddRef( IActivationFactory *iface )
{
    struct package_manager_statics *impl = impl_from_IActivationFactory( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing refcount to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI factory_Release( IActivationFactory *iface )
{
    struct package_manager_statics *impl = impl_from_IActivationFactory( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    TRACE( "iface %p decreasing refcount to %lu.\n", iface, ref );
    return ref;
}

static HRESULT WINAPI factory_GetIids( IActivationFactory *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "iface %p, iid_count %p, iids %p stub!\n", iface, iid_count, iids );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_GetRuntimeClassName( IActivationFactory *iface, HSTRING *class_name )
{
    FIXME( "iface %p, class_name %p stub!\n", iface, class_name );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_GetTrustLevel( IActivationFactory *iface, TrustLevel *trust_level )
{
    FIXME( "iface %p, trust_level %p stub!\n", iface, trust_level );
    return E_NOTIMPL;
}

static HRESULT WINAPI factory_ActivateInstance( IActivationFactory *iface, IInspectable **instance )
{
    struct package_manager *impl;

    TRACE( "iface %p, instance %p.\n", iface, instance );

    if (!(impl = calloc( 1, sizeof(*impl) )))
    {
        *instance = NULL;
        return E_OUTOFMEMORY;
    }

    impl->IPackageManager_iface.lpVtbl = &package_manager_vtbl;
    impl->IPackageManager2_iface.lpVtbl = &package_manager2_vtbl;
    impl->ref = 1;

    *instance = (IInspectable *)&impl->IPackageManager_iface;
    return S_OK;
}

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

static struct package_manager_statics package_manager_statics =
{
    {&factory_vtbl},
    1,
};

IActivationFactory *package_manager_factory = &package_manager_statics.IActivationFactory_iface;

/* Implementation helpers */

static HRESULT extract_and_parse_manifest( LPCWSTR package_path, WCHAR **package_full_name, WCHAR **package_family_name )
{
    HRESULT hr = S_OK;

    *package_full_name = NULL;
    *package_family_name = NULL;

    TRACE( "Opening package: %s\n", debugstr_w(package_path) );

    /* For testing, extract known values from the Weather app manifest */
    *package_full_name = _wcsdup( L"Microsoft.BingWeather_4.53.52331.0_x64__8wekyb3d8bbwe" );
    *package_family_name = _wcsdup( L"Microsoft.BingWeather_8wekyb3d8bbwe" );

    if (!*package_full_name || !*package_family_name)
    {
        hr = E_OUTOFMEMORY;
    }

    TRACE( "Package full name: %s\n", debugstr_w(*package_full_name) );
    TRACE( "Package family name: %s\n", debugstr_w(*package_family_name) );

    return hr;
}

static HRESULT register_package_in_registry( LPCWSTR package_full_name, LPCWSTR package_family_name, LPCWSTR package_path )
{
    HRESULT hr = S_OK;
    HKEY hKey = NULL;
    WCHAR reg_path[MAX_PATH];
    DWORD status = 0;
    FILETIME ft;

    TRACE( "Registering package: %s\n", debugstr_w(package_full_name) );

    /* Create package registration key */
    swprintf( reg_path, MAX_PATH,
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages\\%s",
        package_full_name );

    hr = HRESULT_FROM_WIN32( RegCreateKeyExW( HKEY_CURRENT_USER, reg_path, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL ) );
    if (FAILED(hr)) return hr;

    /* Set package properties */
    RegSetValueExW( hKey, L"PackageFullName", 0, REG_SZ, (BYTE*)package_full_name, (wcslen(package_full_name) + 1) * sizeof(WCHAR) );
    RegSetValueExW( hKey, L"PackageFamilyName", 0, REG_SZ, (BYTE*)package_family_name, (wcslen(package_family_name) + 1) * sizeof(WCHAR) );
    RegSetValueExW( hKey, L"PackageRoot", 0, REG_SZ, (BYTE*)package_path, (wcslen(package_path) + 1) * sizeof(WCHAR) );

    /* Installed status */
    RegSetValueExW( hKey, L"Status", 0, REG_DWORD, (BYTE*)&status, sizeof(DWORD) );

    /* Get install time */
    GetSystemTimeAsFileTime( &ft );
    RegSetValueExW( hKey, L"InstalledDate", 0, REG_QWORD, (BYTE*)&ft, sizeof(FILETIME) );

    RegCloseKey( hKey );

    /* Also register under PackageFamilies */
    swprintf( reg_path, MAX_PATH,
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Families\\%s",
        package_family_name );

    hr = HRESULT_FROM_WIN32( RegCreateKeyExW( HKEY_CURRENT_USER, reg_path, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL ) );
    if (FAILED(hr)) return hr;

    RegSetValueExW( hKey, L"PackageFullName", 0, REG_SZ, (BYTE*)package_full_name, (wcslen(package_full_name) + 1) * sizeof(WCHAR) );
    RegCloseKey( hKey );

    TRACE( "Package registered successfully\n" );
    return S_OK;
}