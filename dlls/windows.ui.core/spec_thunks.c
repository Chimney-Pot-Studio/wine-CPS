/*
 * Windows.UI.Core spec thunk implementations
 * These are the C functions that the spec file generates thunks for
 */

#include "private.h"
#include <stdlib.h>

WINE_DEFAULT_DEBUG_CHANNEL(wui);

// Thread-local storage for current CoreWindow
static CoreWindowImpl* g_currentCoreWindow = NULL;

// CoreWindow method thunks
HRESULT WINAPI CoreWindow_Activate(ICoreWindow* iface)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->Activate(iface);
}

HRESULT WINAPI CoreWindow_get_Visible(ICoreWindow* iface, BOOL* visible)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_Visible(iface, visible);
}

HRESULT WINAPI CoreWindow_put_Visible(ICoreWindow* iface, BOOL visible)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->put_Visible(iface, visible);
}

HRESULT WINAPI CoreWindow_get_Bounds(ICoreWindow* iface, RECT* bounds)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_Bounds(iface, bounds);
}

HRESULT WINAPI CoreWindow_Close(ICoreWindow* iface)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->Close(iface);
}

HRESULT WINAPI CoreWindow_get_CoreInputDeviceTypes(ICoreWindow* iface, int* types)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_CoreInputDeviceTypes(iface, types);
}

HRESULT WINAPI CoreWindow_get_CustomProperties(ICoreWindow* iface, IUnknown** properties)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_CustomProperties(iface, properties);
}

HRESULT WINAPI CoreWindow_get_Dispatcher(ICoreWindow* iface, ICoreDispatcher** dispatcher)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_Dispatcher(iface, dispatcher);
}

HRESULT WINAPI CoreWindow_get_IsInputEnabled(ICoreWindow* iface, BOOL* enabled)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_IsInputEnabled(iface, enabled);
}

HRESULT WINAPI CoreWindow_put_IsInputEnabled(ICoreWindow* iface, BOOL enabled)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->put_IsInputEnabled(iface, enabled);
}

HRESULT WINAPI CoreWindow_get_AutomationHostProvider(ICoreWindow* iface, IUnknown** provider)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_AutomationHostProvider(iface, (IInspectable**)provider);
}

HRESULT WINAPI CoreWindow_get_PointerPosition(ICoreWindow* iface, POINT* position)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_PointerPosition(iface, position);
}

HRESULT WINAPI CoreWindow_get_PointerCursor(ICoreWindow* iface, IUnknown** cursor)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->get_PointerCursor(iface, cursor);
}

HRESULT WINAPI CoreWindow_put_PointerCursor(ICoreWindow* iface, IUnknown* cursor)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->put_PointerCursor(iface, cursor);
}

HRESULT WINAPI CoreWindow_Add_EventHandler(ICoreWindow* iface, int eventType, void* callback, EventRegistrationToken* token)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->add_Activated(iface, callback, token);
}

HRESULT WINAPI CoreWindow_Remove_EventHandler(ICoreWindow* iface, int eventType, EventRegistrationToken token)
{
    CoreWindowImpl* window = (CoreWindowImpl*)iface;
    return window->lpVtbl->remove_Activated(iface, token);
}

// CoreDispatcher method thunks
HRESULT WINAPI CoreDispatcher_RunAsync(ICoreDispatcher* iface, CoreDispatcherPriority priority, IUnknown* handler, IAsyncAction** asyncAction)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->RunAsync(iface, priority, handler, asyncAction);
}

HRESULT WINAPI CoreDispatcher_RunIdleAsync(ICoreDispatcher* iface, IUnknown* handler, IAsyncAction** asyncAction)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->RunIdleAsync(iface, handler, asyncAction);
}

HRESULT WINAPI CoreDispatcher_StopProcessEvents(ICoreDispatcher* iface)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->StopProcessEvents(iface);
}

HRESULT WINAPI CoreDispatcher_ProcessEvents(ICoreDispatcher* iface, int options, IAsyncAction** asyncAction)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->ProcessEvents(iface, options, asyncAction);
}

HRESULT WINAPI CoreDispatcher_get_HasThreadAccess(ICoreDispatcher* iface, BOOL* hasAccess)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->get_HasThreadAccess(iface, hasAccess);
}

HRESULT WINAPI CoreDispatcher_put_Priority(ICoreDispatcher* iface, int priority)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->put_Priority(iface, priority);
}

HRESULT WINAPI CoreDispatcher_get_Priority(ICoreDispatcher* iface, int* priority)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->get_Priority(iface, priority);
}

HRESULT WINAPI CoreDispatcher_Remove_EventHandler(ICoreDispatcher* iface, EventRegistrationToken token)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->remove_EventHandler(iface, token);
}

HRESULT WINAPI CoreDispatcher_Add_EventHandler(ICoreDispatcher* iface, int eventType, void* callback, EventRegistrationToken* token)
{
    CoreDispatcherImpl* dispatcher = (CoreDispatcherImpl*)iface;
    return dispatcher->lpVtbl->add_EventHandler(iface, eventType, callback, token);
}