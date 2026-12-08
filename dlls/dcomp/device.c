/*
 * Copyright 2020 Nikolay Sivov for CodeWeavers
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
#include <stdarg.h>

/* Define GUIDs for interfaces not in uuid library - must come before including headers */
#define INITGUID
#include <initguid.h>

#include "windef.h"
#include "winbase.h"
#include "objidl.h"
#define COBJMACROS
#include "dxgi.h"
#include "dcomp.h"
#include "winstring.h"
#include "wine/debug.h"
#include "inspectable.h"
#include "activation.h"

WINE_DEFAULT_DEBUG_CHANNEL(dcomp);

/* Forward declarations */
struct dcomp_device;
struct dcomp_visual;
struct dcomp_surface;

HRESULT dcomp_visual_create( struct dcomp_device *device, IDCompositionVisual **visual );
HRESULT dcomp_surface_create( struct dcomp_device *device, UINT width, UINT height, DXGI_FORMAT format, DXGI_ALPHA_MODE alpha_mode, IDCompositionSurface **surface );

/* DCompositionDevice implementation */
struct dcomp_device
{
    IDCompositionDevice IDCompositionDevice_iface;
    IInspectable IInspectable_iface;
    LONG ref;
    IDXGIDevice *dxgi_device;
    CRITICAL_SECTION cs;
};

static inline struct dcomp_device *impl_from_IDCompositionDevice( IDCompositionDevice *iface )
{
    return CONTAINING_RECORD( iface, struct dcomp_device, IDCompositionDevice_iface );
}

static inline struct dcomp_device *impl_from_IInspectable( IInspectable *iface )
{
    return CONTAINING_RECORD( iface, struct dcomp_device, IInspectable_iface );
}

/* IInspectable vtable for dcomp_device */
static HRESULT WINAPI dcomp_device_IInspectable_QueryInterface( IInspectable *iface, REFIID iid, void **out )
{
    struct dcomp_device *impl = impl_from_IInspectable( iface );
    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IDCompositionDevice ))
    {
        *out = &impl->IDCompositionDevice_iface;
        impl->ref++;
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dcomp_device_IInspectable_AddRef( IInspectable *iface )
{
    struct dcomp_device *impl = impl_from_IInspectable( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing ref to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI dcomp_device_IInspectable_Release( IInspectable *iface )
{
    struct dcomp_device *impl = impl_from_IInspectable( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    TRACE( "iface %p decreasing ref to %lu.\n", iface, ref );
    if (!ref)
    {
        DeleteCriticalSection( &impl->cs );
        if (impl->dxgi_device) IDXGIDevice_Release( impl->dxgi_device );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dcomp_device_IInspectable_GetIids( IInspectable *iface, ULONG *iid_count, IID **iids )
{
    FIXME( "iface %p, iid_count %p, iids %p stub!\n", iface, iid_count, iids );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_IInspectable_GetRuntimeClassName( IInspectable *iface, HSTRING *class_name )
{
    FIXME( "iface %p, class_name %p stub!\n", iface, class_name );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_IInspectable_GetTrustLevel( IInspectable *iface, TrustLevel *trust_level )
{
    FIXME( "iface %p, trust_level %p stub!\n", iface, trust_level );
    return E_NOTIMPL;
}

static const struct IInspectableVtbl iinspectable_vtbl =
{
    dcomp_device_IInspectable_QueryInterface,
    dcomp_device_IInspectable_AddRef,
    dcomp_device_IInspectable_Release,
    dcomp_device_IInspectable_GetIids,
    dcomp_device_IInspectable_GetRuntimeClassName,
    dcomp_device_IInspectable_GetTrustLevel,
};

/* DCompositionDevice implementation */
static HRESULT WINAPI dcomp_device_QueryInterface( IDCompositionDevice *iface, REFIID iid, void **out )
{
    struct dcomp_device *impl = impl_from_IDCompositionDevice( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IDCompositionDevice ))
    {
        *out = &impl->IDCompositionDevice_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dcomp_device_AddRef( IDCompositionDevice *iface )
{
    struct dcomp_device *impl = impl_from_IDCompositionDevice( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing ref to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI dcomp_device_Release( IDCompositionDevice *iface )
{
    struct dcomp_device *impl = impl_from_IDCompositionDevice( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    TRACE( "iface %p decreasing ref to %lu.\n", iface, ref );

    if (!ref)
    {
        DeleteCriticalSection( &impl->cs );
        if (impl->dxgi_device) IDXGIDevice_Release( impl->dxgi_device );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dcomp_device_Commit( IDCompositionDevice *iface )
{
    TRACE( "iface %p.\n", iface );
    return S_OK;
}

static HRESULT WINAPI dcomp_device_WaitForCommitCompletion( IDCompositionDevice *iface )
{
    TRACE( "iface %p stub!\n", iface );
    return S_OK;
}

static HRESULT WINAPI dcomp_device_GetFrameStatistics( IDCompositionDevice *iface, DCOMPOSITION_FRAME_STATISTICS *statistics )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateTargetForHwnd( IDCompositionDevice *iface, HWND hwnd, BOOL topmost, IDCompositionTarget **target )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateVisual( IDCompositionDevice *iface, IDCompositionVisual **visual )
{
    struct dcomp_device *impl = impl_from_IDCompositionDevice( iface );

    TRACE( "iface %p, visual %p.\n", iface, visual );

    if (!visual) return E_POINTER;

    return dcomp_visual_create( impl, visual );
}

static HRESULT WINAPI dcomp_device_CreateSurface( IDCompositionDevice *iface, UINT width, UINT height, DXGI_FORMAT pixel_format, DXGI_ALPHA_MODE alpha_mode, IDCompositionSurface **surface )
{
    struct dcomp_device *impl = impl_from_IDCompositionDevice( iface );

    TRACE( "iface %p, width %u, height %u, format %#x, alpha_mode %#x, surface %p.\n",
           iface, width, height, pixel_format, alpha_mode, surface );

    if (!surface) return E_POINTER;

    return dcomp_surface_create( impl, width, height, pixel_format, alpha_mode, surface );
}

static HRESULT WINAPI dcomp_device_CreateVirtualSurface( IDCompositionDevice *iface, UINT width, UINT height, DXGI_FORMAT pixel_format, DXGI_ALPHA_MODE alpha_mode, IDCompositionVirtualSurface **surface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateSurfaceFromHandle( IDCompositionDevice *iface, HANDLE handle, IUnknown **surface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateSurfaceFromHwnd( IDCompositionDevice *iface, HWND hwnd, IUnknown **surface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateTranslateTransform( IDCompositionDevice *iface, IDCompositionTranslateTransform **transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateScaleTransform( IDCompositionDevice *iface, IDCompositionScaleTransform **transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateRotateTransform( IDCompositionDevice *iface, IDCompositionRotateTransform **transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateSkewTransform( IDCompositionDevice *iface, IDCompositionSkewTransform **transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateMatrixTransform( IDCompositionDevice *iface, IDCompositionMatrixTransform **transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateTransformGroup( IDCompositionDevice *iface, IDCompositionTransform **transforms, UINT elements, IDCompositionTransform **transform_group )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateTranslateTransform3D( IDCompositionDevice *iface, IDCompositionTranslateTransform3D **transform_3d )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateScaleTransform3D( IDCompositionDevice *iface, IDCompositionScaleTransform3D **transform_3d )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_device_CreateRotateTransform3D( IDCompositionDevice *iface, IDCompositionRotateTransform3D **transform_3d )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static const struct IDCompositionDeviceVtbl dcomp_device_vtbl =
{
    BEGIN_INTERFACE
    dcomp_device_QueryInterface,
    dcomp_device_AddRef,
    dcomp_device_Release,
    dcomp_device_Commit,
    dcomp_device_WaitForCommitCompletion,
    dcomp_device_GetFrameStatistics,
    dcomp_device_CreateTargetForHwnd,
    dcomp_device_CreateVisual,
    dcomp_device_CreateSurface,
    dcomp_device_CreateVirtualSurface,
    dcomp_device_CreateSurfaceFromHandle,
    dcomp_device_CreateSurfaceFromHwnd,
    dcomp_device_CreateTranslateTransform,
    dcomp_device_CreateScaleTransform,
    dcomp_device_CreateRotateTransform,
    dcomp_device_CreateSkewTransform,
    dcomp_device_CreateMatrixTransform,
    dcomp_device_CreateTransformGroup,
    dcomp_device_CreateTranslateTransform3D,
    dcomp_device_CreateScaleTransform3D,
    dcomp_device_CreateRotateTransform3D,
    END_INTERFACE
};

/* DCompositionVisual implementation */
struct dcomp_visual
{
    IDCompositionVisual IDCompositionVisual_iface;
    LONG ref;
    struct dcomp_device *device;
    struct dcomp_visual *parent;
};

static inline struct dcomp_visual *impl_from_IDCompositionVisual( IDCompositionVisual *iface )
{
    return CONTAINING_RECORD( iface, struct dcomp_visual, IDCompositionVisual_iface );
}

static HRESULT WINAPI dcomp_visual_QueryInterface( IDCompositionVisual *iface, REFIID iid, void **out )
{
    struct dcomp_visual *impl = impl_from_IDCompositionVisual( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IDCompositionVisual ))
    {
        *out = &impl->IDCompositionVisual_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dcomp_visual_AddRef( IDCompositionVisual *iface )
{
    struct dcomp_visual *impl = impl_from_IDCompositionVisual( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing ref to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI dcomp_visual_Release( IDCompositionVisual *iface )
{
    struct dcomp_visual *impl = impl_from_IDCompositionVisual( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    TRACE( "iface %p decreasing ref to %lu.\n", iface, ref );

    if (!ref)
    {
        if (impl->device) IDCompositionDevice_Release( &impl->device->IDCompositionDevice_iface );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dcomp_visual_SetOffsetXAnimation( IDCompositionVisual *iface, IDCompositionAnimation *animation )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetOffsetX( IDCompositionVisual *iface, float offset_x )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetOffsetYAnimation( IDCompositionVisual *iface, IDCompositionAnimation *animation )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetOffsetY( IDCompositionVisual *iface, float offset_y )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetTransformObject( IDCompositionVisual *iface, IDCompositionTransform *transform )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetTransform( IDCompositionVisual *iface, const D2D_MATRIX_3X2_F *matrix )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetTransformParent( IDCompositionVisual *iface, IDCompositionVisual *visual )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetEffect( IDCompositionVisual *iface, IDCompositionEffect *effect )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetBitmapInterpolationMode( IDCompositionVisual *iface, enum DCOMPOSITION_BITMAP_INTERPOLATION_MODE interpolation_mode )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetBorderMode( IDCompositionVisual *iface, enum DCOMPOSITION_BORDER_MODE border_mode )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetClipObject( IDCompositionVisual *iface, IDCompositionClip *clip )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetClip( IDCompositionVisual *iface, const D2D_RECT_F *rect )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_SetContent( IDCompositionVisual *iface, IUnknown *content )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_AddVisual( IDCompositionVisual *iface, IDCompositionVisual *visual, BOOL insert_above, IDCompositionVisual *reference_visual )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_visual_RemoveVisual( IDCompositionVisual *iface, IDCompositionVisual *visual )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static const struct IDCompositionVisualVtbl dcomp_visual_vtbl =
{
    BEGIN_INTERFACE
    dcomp_visual_QueryInterface,
    dcomp_visual_AddRef,
    dcomp_visual_Release,
    dcomp_visual_SetOffsetXAnimation,
    dcomp_visual_SetOffsetX,
    dcomp_visual_SetOffsetYAnimation,
    dcomp_visual_SetOffsetY,
    dcomp_visual_SetTransformObject,
    dcomp_visual_SetTransform,
    dcomp_visual_SetTransformParent,
    dcomp_visual_SetEffect,
    dcomp_visual_SetBitmapInterpolationMode,
    dcomp_visual_SetBorderMode,
    dcomp_visual_SetClipObject,
    dcomp_visual_SetClip,
    dcomp_visual_SetContent,
    dcomp_visual_AddVisual,
    dcomp_visual_RemoveVisual,
    END_INTERFACE
};

HRESULT dcomp_visual_create( struct dcomp_device *device, IDCompositionVisual **visual )
{
    struct dcomp_visual *impl;

    if (!(impl = calloc( 1, sizeof( *impl ) ))) return E_OUTOFMEMORY;

    impl->IDCompositionVisual_iface.lpVtbl = &dcomp_visual_vtbl;
    impl->ref = 1;
    impl->device = device;
    IDCompositionDevice_AddRef( &device->IDCompositionDevice_iface );

    *visual = &impl->IDCompositionVisual_iface;
    TRACE( "created IDCompositionVisual %p.\n", *visual );
    return S_OK;
}

/* DCompositionSurface implementation */
struct dcomp_surface
{
    IDCompositionSurface IDCompositionSurface_iface;
    LONG ref;
    struct dcomp_device *device;
};

static inline struct dcomp_surface *impl_from_IDCompositionSurface( IDCompositionSurface *iface )
{
    return CONTAINING_RECORD( iface, struct dcomp_surface, IDCompositionSurface_iface );
}

static HRESULT WINAPI dcomp_surface_QueryInterface( IDCompositionSurface *iface, REFIID iid, void **out )
{
    struct dcomp_surface *impl = impl_from_IDCompositionSurface( iface );

    TRACE( "iface %p, iid %s, out %p.\n", iface, debugstr_guid( iid ), out );

    if (IsEqualGUID( iid, &IID_IUnknown ) ||
        IsEqualGUID( iid, &IID_IInspectable ) ||
        IsEqualGUID( iid, &IID_IDCompositionSurface ))
    {
        *out = &impl->IDCompositionSurface_iface;
        IInspectable_AddRef( *out );
        return S_OK;
    }

    FIXME( "%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid( iid ) );
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI dcomp_surface_AddRef( IDCompositionSurface *iface )
{
    struct dcomp_surface *impl = impl_from_IDCompositionSurface( iface );
    ULONG ref = InterlockedIncrement( &impl->ref );
    TRACE( "iface %p increasing ref to %lu.\n", iface, ref );
    return ref;
}

static ULONG WINAPI dcomp_surface_Release( IDCompositionSurface *iface )
{
    struct dcomp_surface *impl = impl_from_IDCompositionSurface( iface );
    ULONG ref = InterlockedDecrement( &impl->ref );
    TRACE( "iface %p decreasing ref to %lu.\n", iface, ref );

    if (!ref)
    {
        if (impl->device) IDCompositionDevice_Release( &impl->device->IDCompositionDevice_iface );
        free( impl );
    }
    return ref;
}

static HRESULT WINAPI dcomp_surface_BeginDraw( IDCompositionSurface *iface, const RECT *rect, REFIID iid, void **object, POINT *offset )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_surface_EndDraw( IDCompositionSurface *iface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_surface_SuspendDraw( IDCompositionSurface *iface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_surface_ResumeDraw( IDCompositionSurface *iface )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static HRESULT WINAPI dcomp_surface_Scroll( IDCompositionSurface *iface, const RECT *scroll, const RECT *clip, int offset_x, int offset_y )
{
    TRACE( "iface %p stub!\n", iface );
    return E_NOTIMPL;
}

static const struct IDCompositionSurfaceVtbl dcomp_surface_vtbl =
{
    BEGIN_INTERFACE
    dcomp_surface_QueryInterface,
    dcomp_surface_AddRef,
    dcomp_surface_Release,
    dcomp_surface_BeginDraw,
    dcomp_surface_EndDraw,
    dcomp_surface_SuspendDraw,
    dcomp_surface_ResumeDraw,
    dcomp_surface_Scroll,
    END_INTERFACE
};

HRESULT dcomp_surface_create( struct dcomp_device *device, UINT width, UINT height, DXGI_FORMAT format, DXGI_ALPHA_MODE alpha_mode, IDCompositionSurface **surface )
{
    struct dcomp_surface *impl;

    if (!(impl = calloc( 1, sizeof( *impl ) ))) return E_OUTOFMEMORY;

    impl->IDCompositionSurface_iface.lpVtbl = &dcomp_surface_vtbl;
    impl->ref = 1;
    impl->device = device;
    IDCompositionDevice_AddRef( &device->IDCompositionDevice_iface );

    *surface = &impl->IDCompositionSurface_iface;
    TRACE( "created IDCompositionSurface %p (%ux%u).\n", *surface, width, height );
    return S_OK;
}

/* DCompositionCreateDevice functions */
HRESULT WINAPI DCompositionCreateDevice(IDXGIDevice *dxgi_device, REFIID iid, void **device)
{
    struct dcomp_device *impl;

    TRACE( "%p, %s, %p.\n", dxgi_device, debugstr_guid(iid), device );

    if (!device) return E_POINTER;
    if (!dxgi_device) return E_POINTER;

    if (!(impl = calloc( 1, sizeof( *impl ) ))) return E_OUTOFMEMORY;

    impl->IDCompositionDevice_iface.lpVtbl = &dcomp_device_vtbl;
    impl->IInspectable_iface.lpVtbl = &iinspectable_vtbl;
    impl->ref = 1;
    impl->dxgi_device = dxgi_device;
    IDXGIDevice_AddRef( dxgi_device );
    InitializeCriticalSection( &impl->cs );

    return IInspectable_QueryInterface( (IInspectable*)&impl->IInspectable_iface, iid, device );
}

HRESULT WINAPI DCompositionCreateDevice2(IUnknown *rendering_device, REFIID iid, void **device)
{
    TRACE( "%p, %s, %p stub!\n", rendering_device, debugstr_guid(iid), device );
    return E_NOTIMPL;
}

HRESULT WINAPI DCompositionCreateDevice3(IUnknown *rendering_device, REFIID iid, void **device)
{
    TRACE( "%p, %s, %p stub!\n", rendering_device, debugstr_guid(iid), device );
    return E_NOTIMPL;
}

/* DllGetActivationFactory for WinRT activation */
HRESULT WINAPI DllGetActivationFactory( HSTRING classid, IActivationFactory **factory )
{
    TRACE( "classid %s, factory %p stub!\n", debugstr_hstring( classid ), factory );
    return CLASS_E_CLASSNOTAVAILABLE;
}

/* DllCanUnloadNow */
HRESULT WINAPI DllCanUnloadNow(void)
{
    return S_OK;
}

/* DllGetClassObject */
HRESULT WINAPI DllGetClassObject( REFCLSID clsid, REFIID iid, void **out )
{
    TRACE( "clsid %s, iid %s, out %p stub!\n", debugstr_guid( clsid ), debugstr_guid( iid ), out );
    return CLASS_E_CLASSNOTAVAILABLE;
}