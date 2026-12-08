#ifndef __WINDOWS_UI_CORE_PRIVATE_H__
#define __WINDOWS_UI_CORE_PRIVATE_H__

#define COBJMACROS 1
#define WIDL_using_Windows_UI_Core
#define WIDL_using_Windows_Foundation

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <unknwn.h>
#include <inspectable.h>
#include <eventtoken.h>
#include <hstring.h>
#include <windows.foundation.h>
#include <windows.ui.core.h>

#include <wine/debug.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations of ABI interfaces */
typedef interface ICoreWindow ICoreWindow;
typedef interface ICoreDispatcher ICoreDispatcher;
typedef interface ICoreDispatcherController ICoreDispatcherController;
typedef interface ICoreApplicationView ICoreApplicationView;
typedef interface IAsyncAction IAsyncAction;
typedef interface IActivationFactory IActivationFactory;

/* CoreDispatcher event handler entry */
typedef struct CoreDispatcherEventHandler
{
    void* callback;
    CoreDispatcherPriority priority;
    EventRegistrationToken token;
    struct CoreDispatcherEventHandler* next;
} CoreDispatcherEventHandler;

/* CoreDispatcher2-style vtable: IUnknown(3) + IInspectable(3) + dispatcher methods.
 * We lay out one combined vtable and use it for QI of all dispatcher IIDs. */
typedef struct CoreDispatcher2Vtbl
{
    /* IUnknown */
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IInspectable *This, REFIID riid, void **ppv);
    ULONG   (STDMETHODCALLTYPE *AddRef)(IInspectable *This);
    ULONG   (STDMETHODCALLTYPE *Release)(IInspectable *This);
    /* IInspectable */
    HRESULT (STDMETHODCALLTYPE *GetIids)(IInspectable *This, ULONG *iidCount, IID **iids);
    HRESULT (STDMETHODCALLTYPE *GetRuntimeClassName)(IInspectable *This, HSTRING *className);
    HRESULT (STDMETHODCALLTYPE *GetTrustLevel)(IInspectable *This, TrustLevel *trustLevel);
    /* ICoreDispatcher */
    HRESULT (STDMETHODCALLTYPE *get_HasThreadAccess)(ICoreDispatcher *This, BOOL *value);
    HRESULT (STDMETHODCALLTYPE *ProcessEvents)(ICoreDispatcher *This, int options, IAsyncAction** action);
    HRESULT (STDMETHODCALLTYPE *RunAsync)(ICoreDispatcher *This, int priority, IUnknown *callback, IAsyncAction** action);
    HRESULT (STDMETHODCALLTYPE *RunIdleAsync)(ICoreDispatcher *This, IUnknown *callback, IAsyncAction** action);
    /* ICoreDispatcher2 / our extensions */
    HRESULT (STDMETHODCALLTYPE *StopProcessEvents)(ICoreDispatcher *This);
    HRESULT (STDMETHODCALLTYPE *put_Priority)(ICoreDispatcher *This, int priority);
    HRESULT (STDMETHODCALLTYPE *get_Priority)(ICoreDispatcher *This, int *priority);
    HRESULT (STDMETHODCALLTYPE *remove_EventHandler)(ICoreDispatcher *This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_EventHandler)(ICoreDispatcher *This, int eventType, void *callback, EventRegistrationToken *token);
} CoreDispatcher2Vtbl;

/* CoreDispatcher implementation */
typedef struct CoreDispatcherImpl
{
    CoreDispatcher2Vtbl *lpVtbl;
    LONG refCount;
    HWND window;
    DWORD threadId;
    HANDLE eventQueue;
    CRITICAL_SECTION lock;
    CoreDispatcherPriority priority;
    BOOL hasThreadAccess;
    CoreDispatcherEventHandler* eventHandlers;
    struct CoreDispatcherController* controller;
} CoreDispatcherImpl;

/* CoreDispatcher controller (IUnknown-based) */
typedef struct CoreDispatcherController
{
    IUnknownVtbl *lpVtbl;
    LONG refCount;
    struct CoreDispatcherImpl* dispatcher;
} CoreDispatcherController;

typedef struct CoreWindowVtbl
{
    /* IUnknown */
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IUnknown* This, REFIID riid, void** ppvObject);
    ULONG   (STDMETHODCALLTYPE *AddRef)(IUnknown* This);
    ULONG   (STDMETHODCALLTYPE *Release)(IUnknown* This);
    /* IInspectable */
    HRESULT (STDMETHODCALLTYPE *GetIids)(IInspectable* This, ULONG* iidCount, IID** iids);
    HRESULT (STDMETHODCALLTYPE *GetRuntimeClassName)(IInspectable* This, HSTRING* className);
    HRESULT (STDMETHODCALLTYPE *GetTrustLevel)(IInspectable* This, TrustLevel* trustLevel);
    /* ICoreWindow methods */
    HRESULT (STDMETHODCALLTYPE *get_AutomationHostProvider)(ICoreWindow* This, IInspectable** value);
    HRESULT (STDMETHODCALLTYPE *get_Bounds)(ICoreWindow* This, RECT* value);
    HRESULT (STDMETHODCALLTYPE *get_CustomProperties)(ICoreWindow* This, IUnknown** value);
    HRESULT (STDMETHODCALLTYPE *get_Dispatcher)(ICoreWindow* This, ICoreDispatcher** value);
    HRESULT (STDMETHODCALLTYPE *get_FlowDirection)(ICoreWindow* This, int* value);
    HRESULT (STDMETHODCALLTYPE *put_FlowDirection)(ICoreWindow* This, int value);
    HRESULT (STDMETHODCALLTYPE *get_IsInputEnabled)(ICoreWindow* This, BOOL* value);
    HRESULT (STDMETHODCALLTYPE *put_IsInputEnabled)(ICoreWindow* This, BOOL value);
    HRESULT (STDMETHODCALLTYPE *get_PointerCursor)(ICoreWindow* This, IUnknown** value);
    HRESULT (STDMETHODCALLTYPE *put_PointerCursor)(ICoreWindow* This, IUnknown* value);
    HRESULT (STDMETHODCALLTYPE *get_PointerPosition)(ICoreWindow* This, POINT* value);
    HRESULT (STDMETHODCALLTYPE *get_Visible)(ICoreWindow* This, BOOL* value);
    HRESULT (STDMETHODCALLTYPE *put_Visible)(ICoreWindow* This, BOOL value);
    HRESULT (STDMETHODCALLTYPE *Activate)(ICoreWindow* This);
    HRESULT (STDMETHODCALLTYPE *Close)(ICoreWindow* This);
    HRESULT (STDMETHODCALLTYPE *GetAsyncKeyState)(ICoreWindow* This, int key, int* state);
    HRESULT (STDMETHODCALLTYPE *GetKeyState)(ICoreWindow* This, int key, int* state);
    HRESULT (STDMETHODCALLTYPE *get_CoreInputDeviceTypes)(ICoreWindow* This, int* value);
    HRESULT (STDMETHODCALLTYPE *ReleasePointerCapture)(ICoreWindow* This);
    HRESULT (STDMETHODCALLTYPE *SetPointerCapture)(ICoreWindow* This);
    HRESULT (STDMETHODCALLTYPE *add_Activated)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_Activated)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_AutomationProviderRequested)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_AutomationProviderRequested)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_CharacterReceived)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_CharacterReceived)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_Closed)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_Closed)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_InputEnabled)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_InputEnabled)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_KeyDown)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_KeyDown)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_KeyUp)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_KeyUp)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerCaptureLost)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerCaptureLost)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerEntered)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerEntered)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerExited)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerExited)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerMoved)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerMoved)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerPressed)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerPressed)(ICoreWindow* This, EventRegistrationToken token);
    HRESULT (STDMETHODCALLTYPE *add_PointerReleased)(ICoreWindow* This, IUnknown* handler, EventRegistrationToken* token);
    HRESULT (STDMETHODCALLTYPE *remove_PointerReleased)(ICoreWindow* This, EventRegistrationToken token);
} CoreWindowVtbl;

/* CoreWindow implementation */
typedef struct CoreWindowImpl
{
    CoreWindowVtbl *lpVtbl;
    LONG refCount;
    HWND hwnd;
    RECT bounds;
    BOOL visible;
    BOOL isInputEnabled;
    CoreDispatcherImpl* dispatcher;
    BOOL closed;
} CoreWindowImpl;

/* Internal functions */
HRESULT CoreDispatcher_Impl_Create(CoreDispatcherImpl** dispatcher, HWND hwnd, DWORD threadId);
void CoreDispatcher_Impl_Destroy(CoreDispatcherImpl* dispatcher);
void CoreDispatcher_ProcessEvents_Impl(CoreDispatcherImpl* dispatcher, int options);
BOOL CoreDispatcher_HasThreadAccess(CoreDispatcherImpl* dispatcher);
void CoreDispatcher_QueueEvent(CoreDispatcherImpl* dispatcher, void* callback, CoreDispatcherPriority priority);
void CoreDispatcher_WakeUp(CoreDispatcherImpl* dispatcher);

HRESULT CoreWindow_Impl_Create(CoreWindowImpl** window);
void CoreWindow_Impl_Destroy(CoreWindowImpl* window);
HRESULT CoreWindow_Impl_CreateWindow(CoreWindowImpl* window);
void CoreWindow_Impl_DestroyWindow(CoreWindowImpl* window);

#ifdef __cplusplus
}
#endif

#endif /* __WINDOWS_UI_CORE_PRIVATE_H__ */