#include <camera_sdk/camera.h>
#include <string.h>

/* Compile as plain C and exercise the C export surface directly. */
int check_abi(void) {
    VscCamera *h = NULL;
    const VscFrame *frame = NULL;
    uint32_t count = 42;
    if (vsc_abi_version()!=VSC_ABI_VERSION || strcmp(vsc_version(),"1.0.0")) return 1;
    if (vsc_open("",NULL,&h)!=VSC_INVALID_ARGUMENT || h!=NULL || !*vsc_last_error()) return 2;
    if (vsc_discover(NULL,10,NULL,1,&count)!=VSC_INVALID_ARGUMENT || count!=0) return 3;
    if (vsc_capture_one(NULL,1,&frame)!=VSC_INVALID_ARGUMENT || frame!=NULL) return 4;
    if (vsc_close(NULL)!=VSC_INVALID_ARGUMENT) return 5;
    vsc_release_frame(NULL);
    vsc_destroy(NULL);
    return 0;
}
