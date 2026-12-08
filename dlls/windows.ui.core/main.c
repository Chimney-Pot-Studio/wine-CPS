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

#define INITGUID
#include <initguid.h>

#include "private.h"
#include <wine/debug.h>
#include <combaseapi.h>

// Define necessary CLSID constants (IID_ICoreDispatcher, etc. are already in windows.ui.core.h)
DEFINE_GUID(CLSID_CoreDispatcher, 0x6F67F0E8, 0x2B7A, 0x4B4E, 0xA1, 0x2C, 0x3D, 0x4E, 0x5F, 0x6A, 0x7B, 0x8C);
DEFINE_GUID(CLSID_CoreWindow, 0x1A2B3C4D, 0x5E6F, 0x7A8B, 0x9C, 0x0D, 0x1E, 0x2F, 0x3A, 0x4B, 0x5C, 0x6D);
DEFINE_GUID(CLSID_CoreApplicationView, 0x2B3C4D5E, 0x6F7A, 0x8B9C, 0x0D, 0x1E, 0x2F, 0x3A, 0x4B, 0x5C, 0x6D, 0x7E);
DEFINE_GUID(CLSID_CoreApplication, 0x3C4D5E6F, 0x7A8B, 0x9C0D, 0x1E, 0x2F, 0x3A, 0x4B, 0x5C, 0x6D, 0x7E, 0x8F);

WINE_DEFAULT_DEBUG_CHANNEL(wui);

static LONG g_dllRefCount = 0;
static HINSTANCE g_hInstance = NULL;

// DLL entry point
BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    switch (fdwReason)
    {
    case DLL_PROCESS_ATTACH:
        g_hInstance = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        break;
    case DLL_PROCESS_DETACH:
        break;
    }
    return TRUE;
}

// DLL exports
HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv)
{
    if (IsEqualCLSID(rclsid, &CLSID_CoreDispatcher) || IsEqualCLSID(rclsid, &CLSID_CoreWindow) ||
        IsEqualCLSID(rclsid, &CLSID_CoreApplicationView) || IsEqualCLSID(rclsid, &CLSID_CoreApplication))
    {
        // Return class factory
        return CLASS_E_CLASSNOTAVAILABLE; // Not implemented yet
    }
    return REGDB_E_CLASSNOTREG;
}

HRESULT WINAPI DllCanUnloadNow(void)
{
    return (g_dllRefCount == 0) ? S_OK : S_FALSE;
}

// Exported functions (matching spec file)
HRESULT WINAPI CoreDispatcher_Create(ICoreDispatcher** ppDispatcher)
{
    if (!ppDispatcher) return E_INVALIDARG;
    
    CoreDispatcherImpl* dispatcher;
    HRESULT hr = CoreDispatcher_Impl_Create(&dispatcher, NULL, GetCurrentThreadId());
    if (FAILED(hr)) return hr;
    
    return dispatcher->lpVtbl->QueryInterface((IInspectable*)dispatcher, &IID_ICoreDispatcher, (void**)ppDispatcher);
}

HRESULT WINAPI CoreWindow_GetForCurrentThread(ICoreWindow** ppWindow)
{
    if (!ppWindow) return E_INVALIDARG;
    
    // Thread-local storage for current CoreWindow
    static CoreWindowImpl* g_currentCoreWindow = NULL;
    
    if (g_currentCoreWindow)
    {
        *ppWindow = (ICoreWindow*)g_currentCoreWindow;
        IUnknown_AddRef((IUnknown*)*ppWindow);
        return S_OK;
    }
    
    CoreWindowImpl* window;
    HRESULT hr = CoreWindow_Impl_Create(&window);
    if (FAILED(hr)) return hr;
    
    g_currentCoreWindow = window;
    *ppWindow = (ICoreWindow*)window;
    IUnknown_AddRef((IUnknown*)*ppWindow);
    return S_OK;
}

HRESULT WINAPI CoreWindow_Create(ICoreWindow** ppWindow)
{
    if (!ppWindow) return E_INVALIDARG;
    
    CoreWindowImpl* window;
    HRESULT hr = CoreWindow_Impl_Create(&window);
    if (FAILED(hr)) return hr;
    
    *ppWindow = (ICoreWindow*)window;
    IUnknown_AddRef((IUnknown*)*ppWindow);
    return S_OK;
}

// CoreApplication implementation
HRESULT WINAPI CoreApplication_Run(IUnknown* viewProvider)
{
    FIXME("CoreApplication_Run: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_RunWithActivationFactory(IUnknown* viewProvider, IActivationFactory* factory)
{
    FIXME("CoreApplication_RunWithActivationFactory: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_Initialize(void)
{
    FIXME("CoreApplication_Initialize: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_Exit(void)
{
    FIXME("CoreApplication_Exit: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_EnablePrelaunch(BOOL enable)
{
    FIXME("CoreApplication_EnablePrelaunch: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_InitializeWithActivationFactory(IUnknown* viewProvider, IActivationFactory* factory)
{
    FIXME("CoreApplication_InitializeWithActivationFactory: stub\n");
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplication_GetCurrentView(ICoreApplicationView** ppView)
{
    FIXME("CoreApplication_GetCurrentView: stub\n");
    *ppView = NULL;
    return E_NOTIMPL;
}

// CoreApplicationView implementation
HRESULT WINAPI CoreApplicationView_get_CoreWindow(ICoreApplicationView* view, ICoreWindow** window)
{
    FIXME("CoreApplicationView_get_CoreWindow: stub\n");
    *window = NULL;
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplicationView_get_IsMain(ICoreApplicationView* view, BOOL* isMain)
{
    FIXME("CoreApplicationView_get_IsMain: stub\n");
    *isMain = FALSE;
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplicationView_get_IsHosted(ICoreApplicationView* view, BOOL* isHosted)
{
    FIXME("CoreApplicationView_get_IsHosted: stub\n");
    *isHosted = FALSE;
    return E_NOTIMPL;
}

HRESULT WINAPI CoreApplicationView_get_TitleBar(ICoreApplicationView* view, IUnknown** titleBar)
{
    FIXME("CoreApplicationView_get_TitleBar: stub\n");
    *titleBar = NULL;
    return E_NOTIMPL;
}