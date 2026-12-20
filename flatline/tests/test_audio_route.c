// No endpoint activation in the build suite. Exercise the production MMDevice contract.
#include "flatline_audio_wasapi.c"
#include <assert.h>
#include <stdio.h>

static LPCWSTR route;
static unsigned releases, frees, queries;
static HRESULT WINAPI get_id(IMMDevice *device, LPWSTR *out)
{
    (void)device;
    *out = _wcsdup(route);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static ULONG WINAPI drop_device(IMMDevice *device)
{
    (void)device;
    ++releases;
    return 0;
}
static void WINAPI free_id(void *id)
{
    ++frees;
    free(id);
}
static HRESULT WINAPI get_default(IMMDeviceEnumerator *enumerator, EDataFlow flow, ERole role, IMMDevice **out)
{
    (void)enumerator;
    assert(flow == eRender && role == eConsole);
    ++queries;
    static IMMDeviceVtbl methods = {.Release = drop_device, .GetId = get_id};
    static IMMDevice device = {&methods};
    *out = route ? &device : NULL;
    return route ? S_OK : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}
int main(void)
{
    IMMDeviceEnumeratorVtbl methods = {.GetDefaultAudioEndpoint = get_default};
    IMMDeviceEnumerator enumerator = {&methods};
    IMMNotificationClient *n = &notification;
    uint32_t seen = atomic_load(&output_revision);
    n->lpVtbl->OnDefaultDeviceChanged(n, eCapture, eConsole, L"microphone");
    n->lpVtbl->OnDefaultDeviceChanged(n, eRender, eCommunications, L"headset");
    n->lpVtbl->OnDefaultDeviceChanged(n, eRender, eMultimedia, L"headset");
    assert(atomic_load(&output_revision) == seen);
    route = L"speakers";
    n->lpVtbl->OnDefaultDeviceChanged(n, eRender, eConsole, route);
    assert(atomic_load(&output_revision) != seen);
    assert(output_changed(&enumerator, free_id, L"speakers") == S_FALSE);
    route = L"headset";
    n->lpVtbl->OnDefaultDeviceChanged(n, eRender, eConsole, route);
    assert(output_changed(&enumerator, free_id, L"speakers") == S_OK);
    assert(output_changed(&enumerator, free_id, L"headset") == S_FALSE);
    seen = atomic_load(&output_revision);
    route = NULL;
    n->lpVtbl->OnDefaultDeviceChanged(n, eRender, eConsole, NULL);
    assert(atomic_load(&output_revision) != seen);
    assert(FAILED(output_changed(&enumerator, free_id, L"headset")));
    route = L"speakers";
    assert(output_changed(&enumerator, free_id, L"headset") == S_OK);
    assert(queries == 5 && frees == 4 && releases == 4);
    puts("PASS WASAPI default route: role filter, duplicate, switch, no endpoint, recovery and cleanup");
    return 0;
}
