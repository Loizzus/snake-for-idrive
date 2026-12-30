/* The part of QNX 6.5 libscreen.so.1 used here. The numbers are this head unit's, which differ from newer QNX releases. */
#ifndef SCREEN_ABI_H
#define SCREEN_ABI_H
typedef void *screen_context_t, *screen_window_t, *screen_buffer_t;
enum {
    SCREEN_PROPERTY_DISPLAY = 11, SCREEN_PROPERTY_FORMAT = 14, SCREEN_PROPERTY_ID_STRING = 20, SCREEN_PROPERTY_POINTER = 34,
    SCREEN_PROPERTY_POSITION = 35, SCREEN_PROPERTY_RENDER_BUFFERS = 37, SCREEN_PROPERTY_BUFFER_SIZE = 40,
    SCREEN_PROPERTY_VISIBLE = 43, SCREEN_PROPERTY_STRIDE = 44, SCREEN_PROPERTY_USAGE = 48, SCREEN_PROPERTY_ZORDER = 54,
    SCREEN_PROPERTY_DISPLAY_COUNT = 59, SCREEN_PROPERTY_DISPLAYS = 60,
    SCREEN_FORMAT_RGBA8888 = 8, SCREEN_USAGE_DISPLAY = 1, SCREEN_USAGE_WRITE = 4
};
/* Its functions, X(name without screen_, parameters). They all return an int, 0 when it went well. */
#define SCREEN_FUNCTIONS(X) \
    X(create_context, (screen_context_t *, int)) \
    X(destroy_context, (screen_context_t)) \
    X(create_window_type, (screen_window_t *, screen_context_t, int)) \
    X(destroy_window, (screen_window_t)) \
    X(create_window_group, (screen_window_t, const char *)) \
    X(create_window_buffers, (screen_window_t, int)) \
    X(get_context_property_iv, (screen_context_t, int, int *)) \
    X(get_context_property_pv, (screen_context_t, int, void **)) \
    X(set_window_property_iv, (screen_window_t, int, const int *)) \
    X(set_window_property_cv, (screen_window_t, int, int, const char *)) \
    X(set_window_property_pv, (screen_window_t, int, void **)) \
    X(get_window_property_pv, (screen_window_t, int, void **)) \
    X(get_buffer_property_pv, (screen_buffer_t, int, void **)) \
    X(get_buffer_property_iv, (screen_buffer_t, int, int *)) \
    X(post_window, (screen_window_t, screen_buffer_t, int, const int *, int))
#endif
