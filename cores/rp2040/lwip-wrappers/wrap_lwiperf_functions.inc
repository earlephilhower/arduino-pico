// Machine generated (makewrapper.py).  DO NOT EDIT
void __wrap_lwiperf_abort(void * lwiperf_session) {
#ifdef __FREERTOS
    if (!__isLWIPThread()) {
        __lwiperf_abort_req req = { lwiperf_session };
        __lwip(__lwiperf_abort, &req);
        return;
    }
#endif
    LWIPMutex m;
    __real_lwiperf_abort(lwiperf_session);
}

void * __wrap_lwiperf_start_tcp_client(const ip_addr_t * remote_addr,u16_t remote_port,enum lwiperf_client_type type,lwiperf_report_fn report_fn,void * report_arg) {
#ifdef __FREERTOS
    if (!__isLWIPThread()) {
        void * ret;
        __lwiperf_start_tcp_client_req req = { remote_addr, remote_port, type, report_fn, report_arg, &ret };
        __lwip(__lwiperf_start_tcp_client, &req);
        return ret;
    }
#endif
    LWIPMutex m;
    return __real_lwiperf_start_tcp_client(remote_addr, remote_port, type, report_fn, report_arg);
}

void * __wrap_lwiperf_start_tcp_client_default(const ip_addr_t * remote_addr,lwiperf_report_fn report_fn,void * report_arg) {
#ifdef __FREERTOS
    if (!__isLWIPThread()) {
        void * ret;
        __lwiperf_start_tcp_client_default_req req = { remote_addr, report_fn, report_arg, &ret };
        __lwip(__lwiperf_start_tcp_client_default, &req);
        return ret;
    }
#endif
    LWIPMutex m;
    return __real_lwiperf_start_tcp_client_default(remote_addr, report_fn, report_arg);
}

void * __wrap_lwiperf_start_tcp_server(const ip_addr_t * local_addr,u16_t local_port,lwiperf_report_fn report_fn,void * report_arg) {
#ifdef __FREERTOS
    if (!__isLWIPThread()) {
        void * ret;
        __lwiperf_start_tcp_server_req req = { local_addr, local_port, report_fn, report_arg, &ret };
        __lwip(__lwiperf_start_tcp_server, &req);
        return ret;
    }
#endif
    LWIPMutex m;
    return __real_lwiperf_start_tcp_server(local_addr, local_port, report_fn, report_arg);
}

void * __wrap_lwiperf_start_tcp_server_default(lwiperf_report_fn report_fn,void * report_arg) {
#ifdef __FREERTOS
    if (!__isLWIPThread()) {
        void * ret;
        __lwiperf_start_tcp_server_default_req req = { report_fn, report_arg, &ret };
        __lwip(__lwiperf_start_tcp_server_default, &req);
        return ret;
    }
#endif
    LWIPMutex m;
    return __real_lwiperf_start_tcp_server_default(report_fn, report_arg);
}

