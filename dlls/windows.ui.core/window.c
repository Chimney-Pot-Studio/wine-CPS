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
// CoreWindowImpl implementation
//=============================================================================

static HRESULT WINAPI CoreWindow_QueryInterface(IUnknown* iface, REFIID riid, void** ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IInspectable) || IsEqualIID(riid, &IID_ICoreWindow))
    {
        *ppv = iface;
        IUnknown_AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI CoreWindow_AddRef(IUnknown* iface)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return InterlockedIncrement(&window->refCount);
}

static ULONG WINAPI CoreWindow_Release(IUnknown* iface)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    LONG ref = InterlockedDecrement(&window->refCount);
    if (ref == 0)
    {
        CoreWindow_Impl_Destroy((CoreWindowImpl*)iface);
        return 0;
    }
    return ref;
}

static HRESULT WINAPI CoreWindow_GetIids(IInspectable* iface, ULONG* iidCount, IID** iids)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_GetRuntimeClassName(IInspectable* iface, HSTRING* className)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_GetTrustLevel(IInspectable* iface, TrustLevel* trustLevel)
{
    FIXME("stub\n");
    return E_NOTIMPL;
}

/* All ICoreWindow methods as stubs */
static HRESULT WINAPI CoreWindow_get_AutomationHostProvider(ICoreWindow* iface, IInspectable** value)
{
    FIXME("stub\n"); *value = NULL; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_Bounds(ICoreWindow* iface, RECT* value)
{
    FIXME("stub\n"); *value = (RECT){0}; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_CustomProperties(ICoreWindow* iface, IUnknown** value)
{
    FIXME("stub\n"); *value = NULL; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_Dispatcher(ICoreWindow* iface, ICoreDispatcher** value)
{
    FIXME("stub\n"); *value = NULL; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_FlowDirection(ICoreWindow* iface, int* value)
{
    FIXME("stub\n"); *value = 0; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_put_FlowDirection(ICoreWindow* iface, int value)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_IsInputEnabled(ICoreWindow* iface, BOOL* value)
{
    FIXME("stub\n"); *value = TRUE; return S_OK;
}

static HRESULT WINAPI CoreWindow_put_IsInputEnabled(ICoreWindow* iface, BOOL value)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_PointerCursor(ICoreWindow* iface, IUnknown** value)
{
    FIXME("stub\n"); *value = NULL; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_put_PointerCursor(ICoreWindow* iface, IUnknown* value)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_PointerPosition(ICoreWindow* iface, POINT* value)
{
    FIXME("stub\n"); *value = (POINT){0, 0}; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_Visible(ICoreWindow* iface, BOOL* value)
{
    FIXME("stub\n"); *value = FALSE; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_put_Visible(ICoreWindow* iface, BOOL value)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_Activate(ICoreWindow* iface)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_Close(ICoreWindow* iface)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_GetAsyncKeyState(ICoreWindow* iface, int key, int* state)
{
    FIXME("stub\n"); *state = 0; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_GetKeyState(ICoreWindow* iface, int key, int* state)
{
    FIXME("stub\n"); *state = 0; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_get_CoreInputDeviceTypes(ICoreWindow* iface, int* value)
{
    FIXME("stub\n"); *value = 0; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_ReleasePointerCapture(ICoreWindow* iface)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_SetPointerCapture(ICoreWindow* iface)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_add_Activated(ICoreWindow* iface, IUnknown* handler, EventRegistrationToken* token)
{
    FIXME("stub\n"); token->value = 0; return E_NOTIMPL;
}

static HRESULT WINAPI CoreWindow_remove_Activated(ICoreWindow* iface, EventRegistrationToken token)
{
    FIXME("stub\n"); return E_NOTIMPL;
}

/* VTable matching ICoreWindow: IUnknown(3) + IInspectable(3) + ICoreWindow(methods we implement) */
static const CoreWindowVtbl CoreWindow_vtbl =
{
    // IUnknown
    CoreWindow_QueryInterface,
    CoreWindow_AddRef,
    CoreWindow_Release,
    // IInspectable
    CoreWindow_GetIids,
    CoreWindow_GetRuntimeClassName,
    CoreWindow_GetTrustLevel,
    // ICoreWindow methods
    CoreWindow_get_AutomationHostProvider,
    CoreWindow_get_Bounds,
    CoreWindow_get_CustomProperties,
    CoreWindow_get_Dispatcher,
    CoreWindow_get_FlowDirection,
    CoreWindow_put_FlowDirection,
    CoreWindow_get_IsInputEnabled,
    CoreWindow_put_IsInputEnabled,
    CoreWindow_get_PointerCursor,
    CoreWindow_put_PointerCursor,
    CoreWindow_get_PointerPosition,
    CoreWindow_get_Visible,
    CoreWindow_put_Visible,
    CoreWindow_Activate,
    CoreWindow_Close,
    CoreWindow_GetAsyncKeyState,
    CoreWindow_GetKeyState,
    CoreWindow_get_CoreInputDeviceTypes,
    CoreWindow_ReleasePointerCapture,
    CoreWindow_SetPointerCapture,
    CoreWindow_add_Activated,
    CoreWindow_remove_Activated
};

HRESULT CoreWindow_Impl_Create(CoreWindowImpl** ppWindow)
{
    CoreWindowImpl* window = calloc(1, sizeof(CoreWindowImpl));
    if (!window) return E_OUTOFMEMORY;
    
    window->lpVtbl = (CoreWindowVtbl*)&CoreWindow_vtbl;
    window->refCount = 1;
    window->bounds = (RECT){0, 0, 800, 600};
    window->visible = FALSE;
    window->isInputEnabled = TRUE;
    window->closed = FALSE;
    
    *ppWindow = window;
    return S_OK;
}

void CoreWindow_Impl_Destroy(CoreWindowImpl* window)
{
    if (!window) return;
    
    if (window->hwnd)
    {
        DestroyWindow(window->hwnd);
        window->hwnd = NULL;
    }
    
    if (window->dispatcher)
    {
        CoreDispatcher_Impl_Destroy(window->dispatcher);
        window->dispatcher = NULL;
    }
    
    free(window);
}

HRESULT CoreWindow_Impl_CreateWindow(CoreWindowImpl* window)
{
    if (window->hwnd) return S_OK;
    
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"WineCoreWindowClass";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    
    if (!GetClassInfoW(GetModuleHandleW(NULL), wc.lpszClassName, &wc))
    {
        if (!RegisterClassW(&wc))
        {
            return HRESULT_FROM_WIN32(GetLastError());
        }
    }
    
    RECT rect = window->bounds;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    DWORD exStyle = WS_EX_APPWINDOW;
    
    window->hwnd = CreateWindowExW(
        exStyle,
        L"WineCoreWindowClass",
        L"Wine CoreWindow",
        style,
        rect.left, rect.top,
        rect.right - rect.left,
        rect.bottom - rect.top,
        NULL, NULL, GetModuleHandleW(NULL), NULL
    );
    
    if (!window->hwnd)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    
    SetWindowLongPtrW(window->hwnd, GWLP_USERDATA, (LONG_PTR)window);
    
    return S_OK;
}

void CoreWindow_Impl_DestroyWindow(CoreWindowImpl* window)
{
    if (window->hwnd)
    {
        DestroyWindow(window->hwnd);
        window->hwnd = NULL;
    }
}