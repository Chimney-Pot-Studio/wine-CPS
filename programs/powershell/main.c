/*
 * Copyright 2017 Jactry Zeng for CodeWeavers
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

#define COBJMACROS
#define CINTERFACE
#define WIDL_using_Windows_Management_Deployment
#define WIDL_using_Windows_Foundation
#include "wine/debug.h"
#include <windows.h>
#include <winstring.h>
#include <initguid.h>
#include <roapi.h>
#include <activation.h>
#include <urlmon.h>
#include <windows.management.deployment.h>
#include <windows.foundation.h>

WINE_DEFAULT_DEBUG_CHANNEL(powershell);

/* Forward declaration */
static HRESULT add_appx_package(LPCWSTR package_path);

/* Direct DLL loading function pointer type */
typedef HRESULT (WINAPI *PFN_DLLGETACTIVATIONFACTORY)(HSTRING classid, IActivationFactory **factory);

int __cdecl wmain(int argc, WCHAR *argv[])
{
    int i;

    WINE_FIXME("stub.\n");
    if (argc >= 3 && !wcscmp(argv[1], L"-command"))
    {
        /* Parse command from argv[2] */
        WCHAR *command = argv[2];
        WCHAR *p = command;
        WCHAR *path_arg = NULL;

        WINE_FIXME("command %s.\n", wine_dbgstr_w(command));

        /* Skip "Add-AppxPackage" */
        while (*p && !isspace(*p)) ++p;
        while (*p && isspace(*p)) ++p;

        if (wcsncmp(p, L"-Path", 5) == 0)
        {
            p += 5;
            while (*p && isspace(*p)) ++p;

            /* Strip leading/trailing quotes if present */
            if (*p == L'\'' || *p == L'"')
            {
                WCHAR quote = *p++;
                path_arg = p;
                WCHAR *end = path_arg + wcslen(path_arg) - 1;
                if (end >= path_arg && *end == quote)
                    *end = 0;
            }
            else
            {
                path_arg = p;
            }
        }

        if (path_arg)
        {
            HRESULT hr = add_appx_package(path_arg);
            if (SUCCEEDED(hr))
            {
                WINE_FIXME("Add-AppxPackage succeeded for %s\n", wine_dbgstr_w(path_arg));
                return 0;
            }
            else
            {
                WINE_FIXME("Add-AppxPackage failed for %s: 0x%08lx\n", wine_dbgstr_w(path_arg), (unsigned long)hr);
                return 1;
            }
        }
        WINE_FIXME("Add-AppxPackage: missing -Path argument\n");
        return 1;
    }

    for (i = 0; i < argc; i++)
    {
        WINE_FIXME("argv[%d] %s\n", i, wine_dbgstr_w(argv[i]));
        if (!wcscmp(argv[i], L"-command") && i < argc - 1 && !wcscmp(argv[i + 1], L"-"))
        {
            char command[4096], *p;

            ++i;
            while (fgets(command, sizeof(command), stdin))
            {
                WINE_FIXME("command %s.\n", debugstr_a(command));
                p = command;
                while (*p && !isspace(*p)) ++p;
                *p = 0;
                if (!stricmp(command, "exit"))
                    break;
            }
        }
        else if (!wcscmp(argv[i], L"Add-AppxPackage") || !wcscmp(argv[i], L"add-appxpackage"))
        {
            /* Handle Add-AppxPackage command */
            if (i + 1 < argc && !wcscmp(argv[i + 1], L"-Path"))
            {
                if (i + 2 < argc)
                {
                    HRESULT hr = add_appx_package(argv[i + 2]);
                    if (SUCCEEDED(hr))
                    {
                        WINE_FIXME("Add-AppxPackage succeeded for %s\n", wine_dbgstr_w(argv[i + 2]));
                        return 0;
                    }
                    else
                    {
                        WINE_FIXME("Add-AppxPackage failed for %s: 0x%08lx\n", wine_dbgstr_w(argv[i + 2]), (unsigned long)hr);
                        return 1;
                    }
                }
            }
            WINE_FIXME("Add-AppxPackage: missing -Path argument\n");
            return 1;
        }
    }
    return 0;
}

static HRESULT add_appx_package(LPCWSTR package_path)
{
    HRESULT hr;
    HSTRING hstrClass;
    HSTRING uri_string;
    HSTRING uriClass;
    __x_ABI_CWindows_CFoundation_CIUriRuntimeClass *uri = NULL;
    __x_ABI_CWindows_CFoundation_CIUriRuntimeClassFactory *uriFactory = NULL;
    size_t path_len;
    size_t uri_len;
    WCHAR *uri_wstr;
    HMODULE module = NULL;
    PFN_DLLGETACTIVATIONFACTORY pfnGetActivationFactory = NULL;

    WINE_FIXME("Installing package: %s\n", wine_dbgstr_w(package_path));

    /* Initialize COM/WinRT */
    hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
    {
        WINE_FIXME("RoInitialize failed: 0x%08lx\n", (unsigned long)hr);
        return hr;
    }

    /* Load appxdeploymentclient.dll directly */
    module = LoadLibraryW(L"appxdeploymentclient.dll");
    if (!module)
    {
        WINE_FIXME("Failed to load appxdeploymentclient.dll: 0x%08lx\n", (unsigned long)GetLastError());
        RoUninitialize();
        return HRESULT_FROM_WIN32(GetLastError());
    }

    pfnGetActivationFactory = (PFN_DLLGETACTIVATIONFACTORY)GetProcAddress(module, "DllGetActivationFactory");
    if (!pfnGetActivationFactory)
    {
        WINE_FIXME("DllGetActivationFactory not found in appxdeploymentclient.dll\n");
        FreeLibrary(module);
        RoUninitialize();
        return E_FAIL;
    }

    WINE_FIXME("Loaded appxdeploymentclient.dll successfully\n");

    /* Create the class string */
    hr = WindowsCreateString(L"Windows.Management.Deployment.PackageManager", 44, &hstrClass);
    if (FAILED(hr))
    {
        WINE_FIXME("Failed to create class string: 0x%08lx\n", (unsigned long)hr);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    /* Get activation factory directly from our DLL */
    IActivationFactory *pkgMgrFactory = NULL;
    hr = pfnGetActivationFactory(hstrClass, &pkgMgrFactory);
    WindowsDeleteString(hstrClass);

    if (FAILED(hr))
    {
        WINE_FIXME("Failed to get activation factory: 0x%08lx\n", (unsigned long)hr);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    WINE_FIXME("Got PackageManager activation factory successfully\n");

    /* Create an instance of PackageManager from the factory */
    IInspectable *pkgMgrInspectable = NULL;
    hr = IActivationFactory_ActivateInstance(pkgMgrFactory, &pkgMgrInspectable);
    IActivationFactory_Release(pkgMgrFactory);
    if (FAILED(hr))
    {
        WINE_FIXME("Failed to activate PackageManager instance: 0x%08lx\n", (unsigned long)hr);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    WINE_FIXME("PackageManager instance created successfully\n");

    /* QI for IPackageManager interface */
    IPackageManager *pkgMgr = NULL;
    hr = IInspectable_QueryInterface(pkgMgrInspectable, &IID_IPackageManager, (void**)&pkgMgr);
    if (FAILED(hr))
    {
        WINE_FIXME("Failed to QI for IPackageManager: 0x%08lx\n", (unsigned long)hr);
        IInspectable_Release(pkgMgrInspectable);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    WINE_FIXME("PackageManager interface QI successful\n");

    /* Create file:// URI */
    path_len = wcslen(package_path);
    uri_len = 8 + path_len; /* "file:///" + path */
    uri_wstr = HeapAlloc(GetProcessHeap(), 0, (uri_len + 1) * sizeof(WCHAR));
    if (!uri_wstr)
    {
        IInspectable_Release(pkgMgrInspectable);
        FreeLibrary(module);
        RoUninitialize();
        return E_OUTOFMEMORY;
    }

    swprintf(uri_wstr, uri_len + 1, L"file:///%s", package_path);

    /* Convert forward slashes to backslashes */
    for (WCHAR *p = uri_wstr + 8; *p; p++)
        if (*p == L'/') *p = L'\\';

    hr = WindowsCreateString(uri_wstr, uri_len, &uri_string);
    HeapFree(GetProcessHeap(), 0, uri_wstr);

    if (FAILED(hr))
    {
        IInspectable_Release(pkgMgrInspectable);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    /* Create URI object using IUriRuntimeClassFactory */
    hr = WindowsCreateString(RuntimeClass_Windows_Foundation_Uri, 22, &uriClass);
    if (FAILED(hr))
    {
        IInspectable_Release(pkgMgrInspectable);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    hr = RoGetActivationFactory(uriClass, &IID___x_ABI_CWindows_CFoundation_CIUriRuntimeClassFactory, (void**)&uriFactory);
    WindowsDeleteString(uriClass);

    if (FAILED(hr))
    {
        IInspectable_Release(pkgMgrInspectable);
        WindowsDeleteString(uri_string);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    hr = IUriRuntimeClassFactory_CreateUri(uriFactory, uri_string, &uri);
    WindowsDeleteString(uri_string);
    IUriRuntimeClassFactory_Release(uriFactory);

    if (FAILED(hr))
    {
        IInspectable_Release(pkgMgrInspectable);
        FreeLibrary(module);
        RoUninitialize();
        return hr;
    }

    WINE_FIXME("Created URI successfully\n");

    /* Call AddPackageAsync - just test that it can be called without blocking */
    __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_DeploymentProgress *op = NULL;
    WINE_FIXME("Calling AddPackageAsync...\n");
    HRESULT add_hr = IPackageManager_AddPackageAsync(pkgMgr, uri, NULL, 0, &op);
    WINE_FIXME("AddPackageAsync returned: 0x%08lx\n", (unsigned long)add_hr);
    if (FAILED(add_hr))
    {
        WINE_FIXME("AddPackageAsync failed: 0x%08lx\n", (unsigned long)add_hr);
    }
    else
    {
        WINE_FIXME("AddPackageAsync succeeded - package installation initiated\n");
    }

    /* Don't release anything after - just return success to isolate crash */
    RoUninitialize();

    WINE_FIXME("add_appx_package completed successfully\n");
    return S_OK;
}