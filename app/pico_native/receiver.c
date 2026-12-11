#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <android_native_app_glue.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <arpa/inet.h>
#include <errno.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>
#include "teleop_input.h"

#define LOG(...)                                                               \
    __android_log_print(ANDROID_LOG_INFO, "PicoHaptics", __VA_ARGS__)
#define XR_CHECK(call)                                                         \
    do                                                                         \
    {                                                                          \
        XrResult r_ = (call);                                                  \
        if (XR_FAILED(r_))                                                     \
        {                                                                      \
            LOG("%s failed %d", #call, r_);                                    \
            goto cleanup;                                                      \
        }                                                                      \
    } while (0)
#define EGL_CHECK(call)                                                        \
    do                                                                         \
    {                                                                          \
        if (!(call))                                                           \
        {                                                                      \
            LOG("%s failed EGL 0x%x", #call, eglGetError());                   \
            goto cleanup;                                                      \
        }                                                                      \
    } while (0)

static int listener(void)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr = {.sin_family = AF_INET,
                               .sin_port = htons(18767),
                               .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) || listen(fd, 4))
    {
        close(fd);
        return -1;
    }
    return fd;
}

static bool bound_hand(XrInstance instance, XrSession session, XrAction action,
                       char hand)
{
    XrBoundSourcesForActionEnumerateInfo query = {
        XR_TYPE_BOUND_SOURCES_FOR_ACTION_ENUMERATE_INFO};
    query.action = action;
    XrPath paths[32];
    uint32_t count = 0;
    if (XR_FAILED(xrEnumerateBoundSourcesForAction(session, &query, 32, &count,
                                                   paths)))
    {
        return false;
    }
    const char *prefix = hand == 'L' ? "/user/hand/left/" : "/user/hand/right/";
    for (uint32_t i = 0; i < count; i++)
    {
        char name[XR_MAX_PATH_LENGTH];
        uint32_t length;
        if (XR_SUCCEEDED(xrPathToString(instance, paths[i], sizeof(name),
                                        &length, name)) &&
            strncmp(name, prefix, strlen(prefix)) == 0)
        {
            return true;
        }
    }
    return false;
}

static void format_hand(char *text, size_t size, const TeleopHand *hand, bool fresh)
{
    const bool tracked = fresh && hand->tracked;
    const XrPosef pose = hand->pose;
    snprintf(text, size,
        "{\"tracked\":%s,\"grip\":%.6f,\"trigger\":%.6f,\"thumbstick\":[%.6f,%.6f],"
        "\"position\":[%.8g,%.8g,%.8g],\"orientation_xyzw\":[%.8g,%.8g,%.8g,%.8g]}",
        tracked ? "true" : "false", tracked ? hand->grip : 0.0f,
        tracked ? hand->trigger : 0.0f, tracked ? hand->thumbstick.x : 0.0f,
        tracked ? hand->thumbstick.y : 0.0f,
        pose.position.x, pose.position.y, pose.position.z,
        pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w);
}

static void serve(int fd, int *client, XrInstance instance, XrSession session,
                  XrSessionState state, XrAction action, XrPath hands[2],
                  TeleopSample *sample)
{
    if (*client < 0)
    {
        *client = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    }
    if (*client < 0)
    {
        return;
    }
    unsigned char cmd;
    char reply[1536];
    const int n = recv(*client, &cmd, 1, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
    {
        return;
    }
    if (n == 1)
    {
        const bool right_command = cmd >= 128 && cmd <= 198;
        const bool left_command = cmd >= 1 && cmd <= 71;
        if (left_command || right_command)
        {
            const int index = right_command ? 1 : 0;
            const double now = monotonic_ms();
            const bool fresh = state == XR_SESSION_STATE_FOCUSED && now - sample->time_ms <= 100;
            TeleopHand *hand = &sample->hands[index];
            const float amplitude = fresh && hand->tracked && hand->grip > 0.1f
                ? (cmd - (right_command ? 128 : 1)) / 100.0f : 0.0f;
            if (state == XR_SESSION_STATE_FOCUSED &&
                ((amplitude > 0 && now - hand->last_pulse_ms >= 35) ||
                 (amplitude == 0 && hand->pulsing)))
            {
                hand->haptic_result = apply_pulse(session, action, hands[index], amplitude);
                hand->last_pulse_ms = now;
                hand->pulsing = amplitude > 0 && hand->haptic_result == XR_SUCCESS;
                if (hand->pulsing)
                {
                    ++hand->pulses;
                }
            }

            char left[384], right[384];
            format_hand(left, sizeof(left), &sample->hands[0], fresh);
            format_hand(right, sizeof(right), &sample->hands[1], fresh);
            const XrPosef h = sample->head;
            snprintf(reply, sizeof(reply),
                "{\"type\":\"pico_controller_pose\",\"sequence\":%llu,"
                "\"timestamp_ms\":%.3f,\"reference_space\":\"local\","
                "\"haptic_result\":%d,\"pulses\":%u,\"headset\":{\"tracked\":%s,"
                "\"position\":[%.8g,%.8g,%.8g],\"orientation_xyzw\":[%.8g,%.8g,%.8g,%.8g]},"
                "\"controllers\":{\"left\":%s,\"right\":%s}}",
                (unsigned long long)sample->sequence, sample->time_ms,
                hand->haptic_result, hand->pulses, fresh && sample->head_tracked ? "true" : "false",
                h.position.x, h.position.y, h.position.z, h.orientation.x,
                h.orientation.y, h.orientation.z, h.orientation.w, left, right);
        }
        else if (cmd == 'S')
        {
            snprintf(reply, sizeof(reply),
                     "session_state=%d focused=%d left_bound=%d right_bound=%d",
                     state, state == XR_SESSION_STATE_FOCUSED,
                     bound_hand(instance, session, action, 'L'),
                     bound_hand(instance, session, action, 'R'));
            LOG("%s", reply);
        }
        else
        {
            snprintf(reply, sizeof(reply), "ERROR unknown command");
        }
        send(*client, reply, strlen(reply), MSG_NOSIGNAL);
    }
    close(*client);
    *client = -1;
}

static void bind_profile(XrInstance instance, XrAction buzz,
                         const TeleopActions *actions, const char *profile, bool tracking)
{
    XrInteractionProfileSuggestedBinding info = {
        XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    XrActionSuggestedBinding binds[10];
    const XrAction action_list[] = {buzz, actions->pose, actions->grip,
                                   actions->trigger, actions->thumbstick};
    const char *components[] = {"output/haptic", "input/grip/pose",
                                "input/squeeze/value", "input/trigger/value", "input/thumbstick"};
    const char *sides[] = {"left", "right"};
    if (XR_FAILED(xrStringToPath(instance, profile, &info.interactionProfile)))
    {
        return;
    }
    info.countSuggestedBindings = 0;
    for (int side = 0; side < 2; ++side)
    {
        for (int i = 0; i < (tracking ? 5 : 1); ++i)
        {
            char path[XR_MAX_PATH_LENGTH];
            snprintf(path, sizeof(path), "/user/hand/%s/%s", sides[side], components[i]);
            XrActionSuggestedBinding *binding = &binds[info.countSuggestedBindings++];
            binding->action = action_list[i];
            if (XR_FAILED(xrStringToPath(instance, path, &binding->binding)))
            {
                return;
            }
        }
    }
    info.suggestedBindings = binds;
    LOG("suggest %s result=%d", profile, xrSuggestInteractionProfileBindings(instance, &info));
}

void android_main(struct android_app *app)
{
    XrInstance instance = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrActionSet set = XR_NULL_HANDLE;
    XrSpace space = XR_NULL_HANDLE;
    XrSpace head_space = XR_NULL_HANDLE;
    XrSpace hand_spaces[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    XrSwapchain chain = XR_NULL_HANDLE;
    XrSwapchainImageOpenGLESKHR *images = NULL;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    GLuint fbo = 0;
    int fd = -1, client = -1;
    JNIEnv *env = NULL;
    JavaVM *vm = app->activity->vm;
    if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK)
        return;
    PFN_xrInitializeLoaderKHR init = NULL;
    XR_CHECK(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                   (PFN_xrVoidFunction *)&init));
    XrLoaderInitInfoAndroidKHR loader = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader.applicationVM = vm;
    loader.applicationContext = app->activity->clazz;
    XR_CHECK(init((XrLoaderInitInfoBaseHeaderKHR *)&loader));
    const char *extensions[] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
                                XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
                                XR_BD_CONTROLLER_INTERACTION_EXTENSION_NAME};
    uint32_t extCount = 0, enabled = 2;
    XR_CHECK(xrEnumerateInstanceExtensionProperties(NULL, 0, &extCount, NULL));
    XrExtensionProperties *props = calloc(extCount, sizeof(*props));
    if (!props)
        goto cleanup;
    for (uint32_t i = 0; i < extCount; i++)
        props[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    XrResult er = xrEnumerateInstanceExtensionProperties(NULL, extCount,
                                                         &extCount, props);
    if (XR_SUCCEEDED(er))
        for (uint32_t i = 0; i < extCount; i++)
            if (!strcmp(props[i].extensionName, extensions[2]))
                enabled = 3;
    free(props);
    XR_CHECK(er);
    XrInstanceCreateInfoAndroidKHR android = {
        XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = app->activity->clazz;
    XrInstanceCreateInfo create = {XR_TYPE_INSTANCE_CREATE_INFO};
    create.next = &android;
    create.enabledExtensionCount = enabled;
    create.enabledExtensionNames = extensions;
    strcpy(create.applicationInfo.applicationName, "PICO Native Teleop");
    create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    XR_CHECK(xrCreateInstance(&create, &instance));
    XrSystemGetInfo sys = {XR_TYPE_SYSTEM_GET_INFO};
    sys.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId system;
    XR_CHECK(xrGetSystem(instance, &sys, &system));
    PFN_xrGetOpenGLESGraphicsRequirementsKHR reqfn = NULL;
    XR_CHECK(xrGetInstanceProcAddr(instance,
                                   "xrGetOpenGLESGraphicsRequirementsKHR",
                                   (PFN_xrVoidFunction *)&reqfn));
    XrGraphicsRequirementsOpenGLESKHR req = {
        XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR_CHECK(reqfn(instance, system, &req));
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGL_CHECK(eglInitialize(display, NULL, NULL));
    EGLConfig config;
    EGLint num = 0;
    const EGLint cfg[] = {EGL_RENDERABLE_TYPE,
                          EGL_OPENGL_ES3_BIT,
                          EGL_SURFACE_TYPE,
                          EGL_PBUFFER_BIT,
                          EGL_RED_SIZE,
                          8,
                          EGL_GREEN_SIZE,
                          8,
                          EGL_BLUE_SIZE,
                          8,
                          EGL_NONE};
    EGL_CHECK(eglChooseConfig(display, cfg, &config, 1, &num) && num);
    const EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE},
                 sa[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    ctx = eglCreateContext(display, config, EGL_NO_CONTEXT, ca);
    EGL_CHECK(ctx != EGL_NO_CONTEXT);
    surface = eglCreatePbufferSurface(display, config, sa);
    EGL_CHECK(surface != EGL_NO_SURFACE);
    EGL_CHECK(eglMakeCurrent(display, surface, surface, ctx));
    XrGraphicsBindingOpenGLESAndroidKHR graphics = {
        XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    graphics.display = display;
    graphics.config = config;
    graphics.context = ctx;
    XrSessionCreateInfo sc = {XR_TYPE_SESSION_CREATE_INFO};
    sc.next = &graphics;
    sc.systemId = system;
    XR_CHECK(xrCreateSession(instance, &sc, &session));
    XrPath hands[2];
    XR_CHECK(xrStringToPath(instance, "/user/hand/left", &hands[0]));
    XR_CHECK(xrStringToPath(instance, "/user/hand/right", &hands[1]));
    XrActionSetCreateInfo asc = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(asc.actionSetName, "demo");
    strcpy(asc.localizedActionSetName, "Demo");
    XR_CHECK(xrCreateActionSet(instance, &asc, &set));
    XrActionCreateInfo ac = {XR_TYPE_ACTION_CREATE_INFO};
    ac.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
    strcpy(ac.actionName, "buzz");
    strcpy(ac.localizedActionName, "Buzz");
    ac.countSubactionPaths = 2;
    ac.subactionPaths = hands;
    XrAction buzz;
    XR_CHECK(xrCreateAction(set, &ac, &buzz));
    TeleopActions actions = {0};
    ac.actionType = XR_ACTION_TYPE_POSE_INPUT;
    strcpy(ac.actionName, "hand_pose");
    strcpy(ac.localizedActionName, "Hand pose");
    XR_CHECK(xrCreateAction(set, &ac, &actions.pose));
    ac.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
    strcpy(ac.actionName, "hand_grip");
    strcpy(ac.localizedActionName, "Hand grip");
    XR_CHECK(xrCreateAction(set, &ac, &actions.grip));
    strcpy(ac.actionName, "hand_trigger");
    strcpy(ac.localizedActionName, "Hand trigger");
    XR_CHECK(xrCreateAction(set, &ac, &actions.trigger));
    ac.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
    strcpy(ac.actionName, "hand_thumbstick");
    strcpy(ac.localizedActionName, "Hand thumbstick");
    XR_CHECK(xrCreateAction(set, &ac, &actions.thumbstick));
    bind_profile(instance, buzz, &actions, "/interaction_profiles/khr/simple_controller", false);
    bind_profile(instance, buzz, &actions, "/interaction_profiles/oculus/touch_controller", true);
    bind_profile(instance, buzz, &actions, "/interaction_profiles/bytedance/pico4_controller", true);
    bind_profile(instance, buzz, &actions, "/interaction_profiles/bytedance/pico_neo3_controller", true);
    XrSessionActionSetsAttachInfo attach = {
        XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &set;
    XR_CHECK(xrAttachSessionActionSets(session, &attach));
    XrReferenceSpaceCreateInfo ref = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    ref.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    ref.poseInReferenceSpace.orientation.w = 1;
    XR_CHECK(xrCreateReferenceSpace(session, &ref, &space));
    ref.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR_CHECK(xrCreateReferenceSpace(session, &ref, &head_space));
    XrActionSpaceCreateInfo hand_info = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
    hand_info.action = actions.pose;
    hand_info.poseInActionSpace.orientation.w = 1;
    TeleopSample sample = {0};
    sample.head.orientation.w = 1;
    for (int i = 0; i < 2; ++i)
    {
        hand_info.subactionPath = hands[i];
        XR_CHECK(xrCreateActionSpace(session, &hand_info, &hand_spaces[i]));
        sample.hands[i].pose.orientation.w = 1;
    }
    int64_t formats[128];
    uint32_t count;
    XR_CHECK(xrEnumerateSwapchainFormats(session, 128, &count, formats));
    int64_t format = 0;
    for (uint32_t i = 0; i < count; i++)
        if (formats[i] == GL_RGBA8 || formats[i] == GL_SRGB8_ALPHA8)
        {
            format = formats[i];
            break;
        }
    if (!format)
    {
        LOG("no RGBA swapchain");
        goto cleanup;
    }
    XrSwapchainCreateInfo sw = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sw.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    sw.format = format;
    sw.sampleCount = 1;
    sw.width = 256;
    sw.height = 256;
    sw.faceCount = 1;
    sw.arraySize = 1;
    sw.mipCount = 1;
    XR_CHECK(xrCreateSwapchain(session, &sw, &chain));
    XR_CHECK(xrEnumerateSwapchainImages(chain, 0, &count, NULL));
    images = calloc(count, sizeof(*images));
    if (!images)
        goto cleanup;
    for (uint32_t i = 0; i < count; i++)
        images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    XR_CHECK(xrEnumerateSwapchainImages(chain, count, &count,
                                        (XrSwapchainImageBaseHeader *)images));
    glGenFramebuffers(1, &fbo);
    fd = listener();
    if (fd < 0)
    {
        LOG("loopback listener failed %d", errno);
        goto cleanup;
    }
    bool running = false;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    XrActiveActionSet active = {set, XR_NULL_PATH};
    XrActionsSyncInfo sync = {XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    while (!app->destroyRequested)
    {
        int events;
        struct android_poll_source *source = NULL;
        if (ALooper_pollOnce(running ? 0 : 20, NULL, &events,
                             (void **)&source) >= 0 &&
            source)
            source->process(app, source);
        XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
        while (xrPollEvent(instance, &ev) == XR_SUCCESS)
        {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
            {
                state = ((XrEventDataSessionStateChanged *)&ev)->state;
                LOG("session state=%d", state);
                if (state == XR_SESSION_STATE_READY)
                {
                    XrSessionBeginInfo begin = {XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType =
                        XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XR_CHECK(xrBeginSession(session, &begin));
                    running = true;
                }
                else if (state == XR_SESSION_STATE_STOPPING)
                {
                    XR_CHECK(xrEndSession(session));
                    running = false;
                }
                else if (state == XR_SESSION_STATE_LOSS_PENDING ||
                         state == XR_SESSION_STATE_EXITING)
                    goto cleanup;
            }
            ev.type = XR_TYPE_EVENT_DATA_BUFFER;
            ev.next = NULL;
        }
        if (state == XR_SESSION_STATE_FOCUSED)
            XR_CHECK(xrSyncActions(session, &sync));
        serve(fd, &client, instance, session, state, buzz, hands, &sample);
        if (!running)
            continue;
        XrFrameWaitInfo wait = {XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState frame = {XR_TYPE_FRAME_STATE};
        XR_CHECK(xrWaitFrame(session, &wait, &frame));
        sample_input(&sample, session, space, head_space, hand_spaces, &actions,
                     hands, frame.predictedDisplayTime, state == XR_SESSION_STATE_FOCUSED);
        XrFrameBeginInfo begin = {XR_TYPE_FRAME_BEGIN_INFO};
        XR_CHECK(xrBeginFrame(session, &begin));
        XrCompositionLayerProjectionView views[2] = {
            {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
            {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        XrCompositionLayerProjection layer = {
            XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        layer.space = space;
        layer.views = views;
        layer.viewCount = 2;
        XrCompositionLayerBaseHeader *base =
            (XrCompositionLayerBaseHeader *)&layer;
        XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
        end.displayTime = frame.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        if (frame.shouldRender)
        {
            XrViewLocateInfo locate = {XR_TYPE_VIEW_LOCATE_INFO};
            locate.viewConfigurationType =
                XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            locate.displayTime = end.displayTime;
            locate.space = space;
            XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
            XrViewState vs = {XR_TYPE_VIEW_STATE};
            uint32_t n;
            XR_CHECK(xrLocateViews(session, &locate, &vs, 2, &n, v));
            if (n == 2 &&
                (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) &&
                (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT))
            {
                uint32_t idx;
                XrSwapchainImageAcquireInfo ai = {
                    XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                XR_CHECK(xrAcquireSwapchainImage(chain, &ai, &idx));
                XrSwapchainImageWaitInfo wi = {
                    XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = XR_INFINITE_DURATION;
                XR_CHECK(xrWaitSwapchainImage(chain, &wi));
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                       GL_TEXTURE_2D, images[idx].image, 0);
                glClearColor(.03f, sample.head_tracked ? .18f : .07f, .14f, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                glFlush();
                XrSwapchainImageReleaseInfo rel = {
                    XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                XR_CHECK(xrReleaseSwapchainImage(chain, &rel));
                for (int i = 0; i < 2; i++)
                {
                    views[i].pose = v[i].pose;
                    views[i].fov = v[i].fov;
                    views[i].subImage.swapchain = chain;
                    views[i].subImage.imageRect.extent =
                        (XrExtent2Di){256, 256};
                }
                end.layerCount = 1;
                end.layers = (const XrCompositionLayerBaseHeader *const *)&base;
            }
        }
        XR_CHECK(xrEndFrame(session, &end));
    }
cleanup:
    if (client >= 0)
        close(client);
    if (fd >= 0)
        close(fd);
    if (fbo)
        glDeleteFramebuffers(1, &fbo);
    free(images);
    if (chain)
        xrDestroySwapchain(chain);
    for (int i = 0; i < 2; ++i)
    {
        if (hand_spaces[i])
        {
            xrDestroySpace(hand_spaces[i]);
        }
    }
    if (head_space)
    {
        xrDestroySpace(head_space);
    }
    if (space)
        xrDestroySpace(space);
    if (session)
        xrDestroySession(session);
    if (set)
        xrDestroyActionSet(set);
    if (instance)
        xrDestroyInstance(instance);
    if (display != EGL_NO_DISPLAY)
    {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface)
            eglDestroySurface(display, surface);
        if (ctx)
            eglDestroyContext(display, ctx);
        eglTerminate(display);
    }
    (*vm)->DetachCurrentThread(vm);
    ANativeActivity_finish(app->activity);
    while (!app->destroyRequested)
    {
        struct android_poll_source *s = NULL;
        int e;
        if (ALooper_pollOnce(100, NULL, &e, (void **)&s) >= 0 && s)
            s->process(app, s);
    }
}
