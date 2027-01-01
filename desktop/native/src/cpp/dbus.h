// libdbus, loaded at run time: the build has no D-Bus headers.
#ifndef CRYSTAL_DESKTOP_DBUS_H
#define CRYSTAL_DESKTOP_DBUS_H

#include <dlfcn.h>
#include <string>

namespace desktop {

// Opaque to us, and larger than libdbus's own
struct Message;
struct Connection;
struct Iter { void* space[16]; };
struct Error { const char* name; const char* message; void* space[8]; };

struct DBus {
    void (*error_init)(Error*);
    void (*error_free)(Error*);
    int (*threads_init_default)();
    Connection* (*bus_get_private)(int, Error*);
    const char* (*bus_get_unique_name)(Connection*);
    void (*bus_add_match)(Connection*, const char*, Error*);
    void (*set_exit_on_disconnect)(Connection*, int);
    void (*close)(Connection*);
    void (*unref)(Connection*);
    Message* (*new_method_call)(const char*, const char*, const char*, const char*);
    Message* (*send_with_reply_and_block)(Connection*, Message*, int, Error*);
    int (*send)(Connection*, Message*, unsigned*);
    void (*flush)(Connection*);
    int (*read_write)(Connection*, int);
    Message* (*pop_message)(Connection*);
    int (*is_signal)(Message*, const char*, const char*);
    const char* (*get_path)(Message*);
    void (*message_unref)(Message*);
    void (*init_append)(Message*, Iter*);
    int (*append_basic)(Iter*, int, const void*);
    int (*append_fixed_array)(Iter*, int, const void*, int);
    int (*open_container)(Iter*, int, const char*, Iter*);
    int (*close_container)(Iter*, Iter*);
    int (*iter_init)(Message*, Iter*);
    int (*get_arg_type)(Iter*);
    void (*get_basic)(Iter*, void*);
    void (*recurse)(Iter*, Iter*);
    int (*next)(Iter*);
    int (*request_name)(Connection*, const char*, unsigned, Error*);
    Message* (*new_method_return)(Message*);
    Message* (*new_signal)(const char*, const char*, const char*);
    Message* (*new_error)(Message*, const char*, const char*);
    int (*is_method_call)(Message*, const char*, const char*);
    const char* (*get_interface)(Message*);
    const char* (*get_member)(Message*);
    bool loaded;

    template <class F>
    void load(void* library, F& function, const char* name) {
        function = (F) dlsym(library, name);
        loaded = loaded && function;
    }

    DBus() {
        void* library = dlopen("libdbus-1.so.3", RTLD_LAZY);
        loaded = library != nullptr;
        if (!loaded) return;
        load(library, error_init, "dbus_error_init");
        load(library, error_free, "dbus_error_free");
        load(library, threads_init_default, "dbus_threads_init_default");
        load(library, bus_get_private, "dbus_bus_get_private");
        load(library, bus_get_unique_name, "dbus_bus_get_unique_name");
        load(library, bus_add_match, "dbus_bus_add_match");
        load(library, set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
        load(library, close, "dbus_connection_close");
        load(library, unref, "dbus_connection_unref");
        load(library, new_method_call, "dbus_message_new_method_call");
        load(library, send_with_reply_and_block, "dbus_connection_send_with_reply_and_block");
        load(library, send, "dbus_connection_send");
        load(library, flush, "dbus_connection_flush");
        load(library, read_write, "dbus_connection_read_write");
        load(library, pop_message, "dbus_connection_pop_message");
        load(library, is_signal, "dbus_message_is_signal");
        load(library, get_path, "dbus_message_get_path");
        load(library, message_unref, "dbus_message_unref");
        load(library, init_append, "dbus_message_iter_init_append");
        load(library, append_basic, "dbus_message_iter_append_basic");
        load(library, append_fixed_array, "dbus_message_iter_append_fixed_array");
        load(library, open_container, "dbus_message_iter_open_container");
        load(library, close_container, "dbus_message_iter_close_container");
        load(library, iter_init, "dbus_message_iter_init");
        load(library, get_arg_type, "dbus_message_iter_get_arg_type");
        load(library, get_basic, "dbus_message_iter_get_basic");
        load(library, recurse, "dbus_message_iter_recurse");
        load(library, next, "dbus_message_iter_next");
        load(library, request_name, "dbus_bus_request_name");
        load(library, new_method_return, "dbus_message_new_method_return");
        load(library, new_signal, "dbus_message_new_signal");
        load(library, new_error, "dbus_message_new_error");
        load(library, is_method_call, "dbus_message_is_method_call");
        load(library, get_interface, "dbus_message_get_interface");
        load(library, get_member, "dbus_message_get_member");
        if (loaded) threads_init_default();
    }
};

inline DBus& dbus() {
    static DBus loaded;
    return loaded;
}

/** A connection of one dialog's own, so no thread shares another's replies. */
struct Bus {
    Connection* connection = nullptr;
    Bus() {
        if (!dbus().loaded) return;
        Error error;
        dbus().error_init(&error);
        connection = dbus().bus_get_private(0 /* the session bus */, &error);
        dbus().error_free(&error);
        if (connection) dbus().set_exit_on_disconnect(connection, 0);
    }
    ~Bus() {
        if (!connection) return;
        dbus().close(connection);
        dbus().unref(connection);
    }
    /** The reply, or null for an error. Takes the call. */
    Message* call(Message* message, int timeout) {
        Error error;
        dbus().error_init(&error);
        Message* reply = dbus().send_with_reply_and_block(connection, message, timeout, &error);
        dbus().error_free(&error);
        dbus().message_unref(message);
        return reply;
    }
};

inline void string(Iter* to, const std::string& text, char type = 's') {
    const char* chars = text.c_str();
    dbus().append_basic(to, type, &chars);
}

}
#endif
