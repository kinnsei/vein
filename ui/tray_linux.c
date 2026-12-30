// Linux StatusNotifierItem tray shim for vein.ui.TrayIcon.Native.
#define _POSIX_C_SOURCE 200809L
// Uses the system libdbus-1 runtime through a narrow manually declared ABI so the UI
// builds without libdbus development headers. Compiled only on Linux (see ui/package.blood).

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dlfcn.h>

typedef uint32_t dbus_uint32_t;
typedef uint32_t dbus_bool_t;
typedef int dbus_int32_t;
typedef int DBusHandlerResult;

typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;

typedef struct DBusError {
    const char *name;
    const char *message;
    unsigned int dummy1 : 1;
    unsigned int dummy2 : 1;
    unsigned int dummy3 : 1;
    unsigned int dummy4 : 1;
    unsigned int dummy5 : 1;
    void *padding1;
} DBusError;

typedef struct DBusMessageIter {
    void *dummy1;
    void *dummy2;
    dbus_uint32_t dummy3;
    int dummy4;
    int dummy5;
    int dummy6;
    int dummy7;
    int dummy8;
    int dummy9;
    int dummy10;
    int dummy11;
    int pad1;
    void *pad2;
    void *pad3;
} DBusMessageIter;

typedef void (*DBusObjectPathUnregisterFunction)(DBusConnection *connection, void *user_data);
typedef int (*DBusObjectPathMessageFunction)(DBusConnection *connection, DBusMessage *message, void *user_data);

typedef struct DBusObjectPathVTable {
    DBusObjectPathUnregisterFunction unregister_function;
    DBusObjectPathMessageFunction message_function;
    void (*dbus_internal_pad1)(void *);
    void (*dbus_internal_pad2)(void *);
    void (*dbus_internal_pad3)(void *);
    void (*dbus_internal_pad4)(void *);
} DBusObjectPathVTable;

typedef struct TrayDbus {
    void (*error_init)(DBusError *error);
    void (*error_free)(DBusError *error);
    dbus_bool_t (*error_is_set)(const DBusError *error);
    DBusConnection *(*bus_get_private)(int type, DBusError *error);
    int (*bus_request_name)(DBusConnection *connection, const char *name, unsigned int flags, DBusError *error);
    void (*connection_set_exit_on_disconnect)(DBusConnection *connection, dbus_bool_t exit_on_disconnect);
    dbus_bool_t (*connection_read_write_dispatch)(DBusConnection *connection, int timeout_milliseconds);
    dbus_bool_t (*connection_send)(DBusConnection *connection, DBusMessage *message, dbus_uint32_t *client_serial);
    void (*connection_flush)(DBusConnection *connection);
    void (*connection_close)(DBusConnection *connection);
    void (*connection_unref)(DBusConnection *connection);
    dbus_bool_t (*connection_register_object_path)(DBusConnection *connection, const char *path, const DBusObjectPathVTable *vtable, void *user_data);
    dbus_bool_t (*connection_unregister_object_path)(DBusConnection *connection, const char *path);
    DBusMessage *(*message_new_method_call)(const char *bus_name, const char *path, const char *iface, const char *method);
    DBusMessage *(*message_new_method_return)(DBusMessage *method_call);
    DBusMessage *(*message_new_signal)(const char *path, const char *iface, const char *name);
    DBusMessage *(*message_new_error)(DBusMessage *reply_to, const char *error_name, const char *error_message);
    void (*message_unref)(DBusMessage *message);
    int (*message_get_type)(DBusMessage *message);
    const char *(*message_get_interface)(DBusMessage *message);
    const char *(*message_get_member)(DBusMessage *message);
    dbus_bool_t (*message_iter_init)(DBusMessage *message, DBusMessageIter *iter);
    dbus_bool_t (*message_iter_next)(DBusMessageIter *iter);
    int (*message_iter_get_arg_type)(DBusMessageIter *iter);
    void (*message_iter_get_basic)(DBusMessageIter *iter, void *value);
    void (*message_iter_init_append)(DBusMessage *message, DBusMessageIter *iter);
    dbus_bool_t (*message_iter_append_basic)(DBusMessageIter *iter, int type, const void *value);
    dbus_bool_t (*message_iter_open_container)(DBusMessageIter *iter, int type, const char *contained_signature, DBusMessageIter *sub);
    dbus_bool_t (*message_iter_close_container)(DBusMessageIter *iter, DBusMessageIter *sub);
} TrayDbus;

static TrayDbus g_dbus;
static void *g_dbus_lib = NULL;
static int g_dbus_state = 0;

#define dbus_error_init g_dbus.error_init
#define dbus_error_free g_dbus.error_free
#define dbus_error_is_set g_dbus.error_is_set
#define dbus_bus_get_private g_dbus.bus_get_private
#define dbus_bus_request_name g_dbus.bus_request_name
#define dbus_connection_set_exit_on_disconnect g_dbus.connection_set_exit_on_disconnect
#define dbus_connection_read_write_dispatch g_dbus.connection_read_write_dispatch
#define dbus_connection_send g_dbus.connection_send
#define dbus_connection_flush g_dbus.connection_flush
#define dbus_connection_close g_dbus.connection_close
#define dbus_connection_unref g_dbus.connection_unref
#define dbus_connection_register_object_path g_dbus.connection_register_object_path
#define dbus_connection_unregister_object_path g_dbus.connection_unregister_object_path
#define dbus_message_new_method_call g_dbus.message_new_method_call
#define dbus_message_new_method_return g_dbus.message_new_method_return
#define dbus_message_new_signal g_dbus.message_new_signal
#define dbus_message_new_error g_dbus.message_new_error
#define dbus_message_unref g_dbus.message_unref
#define dbus_message_get_type g_dbus.message_get_type
#define dbus_message_get_interface g_dbus.message_get_interface
#define dbus_message_get_member g_dbus.message_get_member
#define dbus_message_iter_init g_dbus.message_iter_init
#define dbus_message_iter_next g_dbus.message_iter_next
#define dbus_message_iter_get_arg_type g_dbus.message_iter_get_arg_type
#define dbus_message_iter_get_basic g_dbus.message_iter_get_basic
#define dbus_message_iter_init_append g_dbus.message_iter_init_append
#define dbus_message_iter_append_basic g_dbus.message_iter_append_basic
#define dbus_message_iter_open_container g_dbus.message_iter_open_container
#define dbus_message_iter_close_container g_dbus.message_iter_close_container

static int tray_load_dbus(void) {
    if (g_dbus_state == 1) return 1;
    if (g_dbus_state < 0) return 0;
    void *lib = dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
    if (lib == NULL) lib = dlopen("libdbus-1.so", RTLD_LAZY | RTLD_LOCAL);
    if (lib == NULL) {
        g_dbus_state = -1;
        return 0;
    }
#define LOAD_DBUS(field, name) do { \
        *(void **)(&g_dbus.field) = dlsym(lib, name); \
        if (g_dbus.field == NULL) { dlclose(lib); g_dbus_state = -1; return 0; } \
    } while (0)
    LOAD_DBUS(error_init, "dbus_error_init");
    LOAD_DBUS(error_free, "dbus_error_free");
    LOAD_DBUS(error_is_set, "dbus_error_is_set");
    LOAD_DBUS(bus_get_private, "dbus_bus_get_private");
    LOAD_DBUS(bus_request_name, "dbus_bus_request_name");
    LOAD_DBUS(connection_set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
    LOAD_DBUS(connection_read_write_dispatch, "dbus_connection_read_write_dispatch");
    LOAD_DBUS(connection_send, "dbus_connection_send");
    LOAD_DBUS(connection_flush, "dbus_connection_flush");
    LOAD_DBUS(connection_close, "dbus_connection_close");
    LOAD_DBUS(connection_unref, "dbus_connection_unref");
    LOAD_DBUS(connection_register_object_path, "dbus_connection_register_object_path");
    LOAD_DBUS(connection_unregister_object_path, "dbus_connection_unregister_object_path");
    LOAD_DBUS(message_new_method_call, "dbus_message_new_method_call");
    LOAD_DBUS(message_new_method_return, "dbus_message_new_method_return");
    LOAD_DBUS(message_new_signal, "dbus_message_new_signal");
    LOAD_DBUS(message_new_error, "dbus_message_new_error");
    LOAD_DBUS(message_unref, "dbus_message_unref");
    LOAD_DBUS(message_get_type, "dbus_message_get_type");
    LOAD_DBUS(message_get_interface, "dbus_message_get_interface");
    LOAD_DBUS(message_get_member, "dbus_message_get_member");
    LOAD_DBUS(message_iter_init, "dbus_message_iter_init");
    LOAD_DBUS(message_iter_next, "dbus_message_iter_next");
    LOAD_DBUS(message_iter_get_arg_type, "dbus_message_iter_get_arg_type");
    LOAD_DBUS(message_iter_get_basic, "dbus_message_iter_get_basic");
    LOAD_DBUS(message_iter_init_append, "dbus_message_iter_init_append");
    LOAD_DBUS(message_iter_append_basic, "dbus_message_iter_append_basic");
    LOAD_DBUS(message_iter_open_container, "dbus_message_iter_open_container");
    LOAD_DBUS(message_iter_close_container, "dbus_message_iter_close_container");
#undef LOAD_DBUS
    g_dbus_lib = lib;
    g_dbus_state = 1;
    return 1;
}

#define DBUS_BUS_SESSION 0
#define DBUS_NAME_FLAG_REPLACE_EXISTING 0x2u
#define DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER 1
#define DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER 4
#define DBUS_MESSAGE_TYPE_METHOD_CALL 1
#define DBUS_TYPE_INVALID ((int)'\0')
#define DBUS_TYPE_BOOLEAN ((int)'b')
#define DBUS_TYPE_INT32 ((int)'i')
#define DBUS_TYPE_STRING ((int)'s')
#define DBUS_TYPE_OBJECT_PATH ((int)'o')
#define DBUS_TYPE_ARRAY ((int)'a')
#define DBUS_TYPE_VARIANT ((int)'v')
#define DBUS_TYPE_DICT_ENTRY ((int)'e')
#define DBUS_HANDLER_RESULT_HANDLED 0
#define DBUS_HANDLER_RESULT_NOT_YET_HANDLED 1

#define SNI_PATH "/StatusNotifierItem"
#define SNI_IFACE "org.kde.StatusNotifierItem"
#define PROPS_IFACE "org.freedesktop.DBus.Properties"

typedef struct TrayHandle {
    uint64_t id;
    DBusConnection *conn;
    char bus_name[128];
    char title[256];
    uint32_t icon_state;
    int icon_emitted;
    int title_emitted;
    int clicked;
    int registered;
    int64_t last_register_ms;
} TrayHandle;

static TrayHandle **g_tray_handles = NULL;
static size_t g_tray_count = 0;
static size_t g_tray_cap = 0;
static uint64_t g_tray_next_handle = 1;

static const char *tray_icon_name(uint32_t state) {
    switch (state) {
        case 0: return "network-wired";
        case 1: return "network-vpn";
        case 2: return "network-workgroup";
        default: return "network-offline";
    }
}

static int64_t tray_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}

static TrayHandle *tray_find(uint64_t handle) {
    for (size_t i = 0; i < g_tray_count; i++) {
        if (g_tray_handles[i]->id == handle) return g_tray_handles[i];
    }
    return NULL;
}

static void tray_send_message(DBusConnection *conn, DBusMessage *msg) {
    if (conn == NULL || msg == NULL) return;
    dbus_connection_send(conn, msg, NULL);
    dbus_connection_flush(conn);
    dbus_message_unref(msg);
}

static void tray_emit_signal(TrayHandle *h, const char *name) {
    if (h->conn == NULL) return;
    DBusMessage *sig = dbus_message_new_signal(SNI_PATH, SNI_IFACE, name);
    tray_send_message(h->conn, sig);
}

static int tray_append_property_variant(DBusMessageIter *iter, TrayHandle *h, const char *prop) {
    DBusMessageIter sub;
    if (strcmp(prop, "Category") == 0) {
        const char *v = "ApplicationStatus";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "Id") == 0) {
        const char *v = "vein";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "Title") == 0) {
        const char *v = h->title[0] != '\0' ? h->title : "Vein";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "Status") == 0) {
        const char *v = "Active";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "WindowId") == 0) {
        dbus_int32_t v = 0;
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "i", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_INT32, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "IconName") == 0) {
        const char *v = tray_icon_name(h->icon_state);
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "IconThemePath") == 0 || strcmp(prop, "AttentionIconName") == 0 || strcmp(prop, "OverlayIconName") == 0) {
        const char *v = "";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_STRING, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "ItemIsMenu") == 0) {
        dbus_bool_t v = 0;
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "b", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_BOOLEAN, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    if (strcmp(prop, "Menu") == 0) {
        const char *v = "/NO_DBUSMENU";
        if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "o", &sub)) return 0;
        dbus_message_iter_append_basic(&sub, DBUS_TYPE_OBJECT_PATH, &v);
        return dbus_message_iter_close_container(iter, &sub);
    }
    return 0;
}

static const char *const g_sni_props[] = {
    "Category", "Id", "Title", "Status", "WindowId", "IconName",
    "IconThemePath", "AttentionIconName", "OverlayIconName", "ItemIsMenu", "Menu",
};

static const char *g_introspect_xml =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"org.kde.StatusNotifierItem\">\n"
    "    <method name=\"Activate\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>\n"
    "    <method name=\"SecondaryActivate\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>\n"
    "    <method name=\"ContextMenu\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>\n"
    "    <method name=\"Scroll\"><arg name=\"delta\" type=\"i\" direction=\"in\"/></method>\n"
    "    <signal name=\"NewIcon\"/>\n"
    "    <signal name=\"NewTitle\"/>\n"
    "    <signal name=\"NewStatus\"><arg name=\"status\" type=\"s\"/></signal>\n"
    "    <property name=\"Category\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Id\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Title\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Status\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"WindowId\" type=\"i\" access=\"read\"/>\n"
    "    <property name=\"IconName\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"IconThemePath\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"Menu\" type=\"o\" access=\"read\"/>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Properties\">\n"
    "    <method name=\"Get\"><arg name=\"interface\" type=\"s\" direction=\"in\"/><arg name=\"property\" type=\"s\" direction=\"in\"/><arg name=\"value\" type=\"v\" direction=\"out\"/></method>\n"
    "    <method name=\"GetAll\"><arg name=\"interface\" type=\"s\" direction=\"in\"/><arg name=\"properties\" type=\"a{sv}\" direction=\"out\"/></method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\"><arg name=\"xml\" type=\"s\" direction=\"out\"/></method>\n"
    "  </interface>\n"
    "</node>\n";

static DBusHandlerResult tray_handle_properties(TrayHandle *h, DBusMessage *msg, const char *member) {
    DBusMessageIter iter;
    if (!dbus_message_iter_init(msg, &iter)) return DBUS_HANDLER_RESULT_HANDLED;
    if (strcmp(member, "Get") == 0) {
        if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_STRING) return DBUS_HANDLER_RESULT_HANDLED;
        const char *iface = NULL;
        dbus_message_iter_get_basic(&iter, &iface);
        if (!dbus_message_iter_next(&iter) || dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_STRING) return DBUS_HANDLER_RESULT_HANDLED;
        const char *prop = NULL;
        dbus_message_iter_get_basic(&iter, &prop);
        if (iface == NULL || prop == NULL) return DBUS_HANDLER_RESULT_HANDLED;
        DBusMessage *reply = dbus_message_new_method_return(msg);
        if (reply == NULL) return DBUS_HANDLER_RESULT_HANDLED;
        DBusMessageIter out;
        dbus_message_iter_init_append(reply, &out);
        if (!tray_append_property_variant(&out, h, prop)) {
            dbus_message_unref(reply);
            DBusMessage *err = dbus_message_new_error(msg, "org.freedesktop.DBus.Error.InvalidArgs", "Unknown StatusNotifierItem property");
            tray_send_message(h->conn, err);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        tray_send_message(h->conn, reply);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (strcmp(member, "GetAll") == 0) {
        if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_STRING) return DBUS_HANDLER_RESULT_HANDLED;
        const char *iface = NULL;
        dbus_message_iter_get_basic(&iter, &iface);
        if (iface == NULL) return DBUS_HANDLER_RESULT_HANDLED;
        DBusMessage *reply = dbus_message_new_method_return(msg);
        if (reply == NULL) return DBUS_HANDLER_RESULT_HANDLED;
        DBusMessageIter out;
        dbus_message_iter_init_append(reply, &out);
        DBusMessageIter arr;
        if (!dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "{sv}", &arr)) {
            dbus_message_unref(reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (strcmp(iface, SNI_IFACE) == 0) {
            for (size_t i = 0; i < sizeof(g_sni_props) / sizeof(g_sni_props[0]); i++) {
                DBusMessageIter entry;
                if (!dbus_message_iter_open_container(&arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry)) break;
                const char *key = g_sni_props[i];
                dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
                if (!tray_append_property_variant(&entry, h, key)) {
                    dbus_message_iter_close_container(&arr, &entry);
                    break;
                }
                if (!dbus_message_iter_close_container(&arr, &entry)) break;
            }
        }
        dbus_message_iter_close_container(&out, &arr);
        tray_send_message(h->conn, reply);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static DBusHandlerResult tray_message_handler(DBusConnection *conn, DBusMessage *msg, void *user_data) {
    TrayHandle *h = (TrayHandle *)user_data;
    if (h == NULL || conn == NULL || msg == NULL) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *iface = dbus_message_get_interface(msg);
    const char *member = dbus_message_get_member(msg);
    if (iface == NULL || member == NULL) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (strcmp(iface, PROPS_IFACE) == 0) {
        return tray_handle_properties(h, msg, member);
    }
    if (strcmp(iface, SNI_IFACE) == 0) {
        if (strcmp(member, "Activate") == 0 || strcmp(member, "SecondaryActivate") == 0 || strcmp(member, "ContextMenu") == 0) {
            h->clicked = 1;
            DBusMessage *reply = dbus_message_new_method_return(msg);
            tray_send_message(conn, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (strcmp(member, "Scroll") == 0) {
            DBusMessage *reply = dbus_message_new_method_return(msg);
            tray_send_message(conn, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 && strcmp(member, "Introspect") == 0) {
        DBusMessage *reply = dbus_message_new_method_return(msg);
        if (reply != NULL) {
            DBusMessageIter out;
            dbus_message_iter_init_append(reply, &out);
            const char *xml = g_introspect_xml;
            dbus_message_iter_append_basic(&out, DBUS_TYPE_STRING, &xml);
            tray_send_message(conn, reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (strcmp(iface, "org.freedesktop.DBus.Peer") == 0 && strcmp(member, "Ping") == 0) {
        DBusMessage *reply = dbus_message_new_method_return(msg);
        tray_send_message(conn, reply);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void tray_unregister_handler(DBusConnection *conn, void *user_data) {
    (void)conn;
    (void)user_data;
}

static const DBusObjectPathVTable g_tray_vtable = {
    tray_unregister_handler,
    tray_message_handler,
    NULL,
    NULL,
    NULL,
    NULL,
};

static void tray_register_with_watcher(TrayHandle *h) {
    if (h->conn == NULL) return;
    DBusMessage *msg = dbus_message_new_method_call(
        "org.kde.StatusNotifierWatcher",
        "/StatusNotifierWatcher",
        "org.kde.StatusNotifierWatcher",
        "RegisterStatusNotifierItem");
    if (msg == NULL) return;
    DBusMessageIter iter;
    dbus_message_iter_init_append(msg, &iter);
    const char *name = h->bus_name;
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &name);
    tray_send_message(h->conn, msg);
    h->registered = 1;
    h->last_register_ms = tray_now_ms();
}

static int tray_connect(TrayHandle *h) {
    if (h->conn != NULL) return 1;
    if (!tray_load_dbus()) return 0;
    DBusError err;
    dbus_error_init(&err);
    DBusConnection *conn = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    if (conn == NULL) {
        if (dbus_error_is_set(&err)) dbus_error_free(&err);
        return 0;
    }
    dbus_connection_set_exit_on_disconnect(conn, 0);
    int reply = dbus_bus_request_name(conn, h->bus_name, DBUS_NAME_FLAG_REPLACE_EXISTING, &err);
    if (reply != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER && reply != DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER) {
        if (dbus_error_is_set(&err)) dbus_error_free(&err);
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return 0;
    }
    if (!dbus_connection_register_object_path(conn, SNI_PATH, &g_tray_vtable, h)) {
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return 0;
    }
    h->conn = conn;
    h->registered = 0;
    tray_register_with_watcher(h);
    return 1;
}

static void tray_disconnect(TrayHandle *h) {
    if (h->conn == NULL) return;
    DBusConnection *conn = h->conn;
    h->conn = NULL;
    h->registered = 0;
    dbus_connection_unregister_object_path(conn, SNI_PATH);
    dbus_connection_close(conn);
    dbus_connection_unref(conn);
}

uint64_t blood_tray_create(void) {
    if (!tray_load_dbus()) return 0;
    TrayHandle *h = (TrayHandle *)calloc(1, sizeof(TrayHandle));
    if (h == NULL) return 0;
    h->id = g_tray_next_handle++;
    snprintf(h->bus_name, sizeof(h->bus_name), "org.kde.StatusNotifierItem-%ld-%llu", (long)getpid(), (unsigned long long)h->id);
    snprintf(h->title, sizeof(h->title), "%s", "Vein");
    h->icon_state = 3u;
    if (!tray_connect(h)) {
        free(h);
        return 0;
    }
    if (g_tray_count == g_tray_cap) {
        size_t next_cap = g_tray_cap == 0 ? 4 : g_tray_cap * 2;
        TrayHandle **next = (TrayHandle **)realloc(g_tray_handles, next_cap * sizeof(TrayHandle *));
        if (next == NULL) {
            tray_disconnect(h);
            free(h);
            return 0;
        }
        g_tray_handles = next;
        g_tray_cap = next_cap;
    }
    g_tray_handles[g_tray_count++] = h;
    return h->id;
}

int32_t blood_tray_set_icon(uint64_t handle, uint32_t state) {
    TrayHandle *h = tray_find(handle);
    if (h == NULL) return -1;
    if (!tray_connect(h)) return -1;
    if (h->icon_emitted && h->icon_state == state) return 0;
    h->icon_state = state;
    h->icon_emitted = 1;
    tray_emit_signal(h, "NewIcon");
    return 0;
}

int32_t blood_tray_set_title(uint64_t handle, const char *title) {
    TrayHandle *h = tray_find(handle);
    if (h == NULL) return -1;
    if (!tray_connect(h)) return -1;
    if (title == NULL) title = "Vein";
    if (h->title_emitted && strcmp(h->title, title) == 0) return 0;
    snprintf(h->title, sizeof(h->title), "%s", title);
    h->title_emitted = 1;
    tray_emit_signal(h, "NewTitle");
    return 0;
}

int32_t blood_tray_poll_click(uint64_t handle) {
    TrayHandle *h = tray_find(handle);
    if (h == NULL) return 0;
    if (h->conn == NULL) {
        if (!tray_connect(h)) return 0;
    }
    if (!dbus_connection_read_write_dispatch(h->conn, 0)) {
        tray_disconnect(h);
        return 0;
    }
    if (h->clicked) {
        h->clicked = 0;
        return 1;
    }
    return 0;
}

void blood_tray_activate(void) {
    // The UI window is owned by pkg/ui; clicking the tray item is surfaced through poll_click().
}

void blood_tray_destroy(uint64_t handle) {
    for (size_t i = 0; i < g_tray_count; i++) {
        if (g_tray_handles[i]->id == handle) {
            TrayHandle *h = g_tray_handles[i];
            tray_disconnect(h);
            if (i + 1 < g_tray_count) {
                g_tray_handles[i] = g_tray_handles[g_tray_count - 1];
            }
            g_tray_count--;
            free(h);
            return;
        }
    }
}
