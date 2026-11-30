// Machine generated (makewrapper.py).  DO NOT EDIT
case __lwiperf_abort: {
    __lwiperf_abort_req *r = (__lwiperf_abort_req *)w.req;
    __real_lwiperf_abort(r->lwiperf_session);
    break;
}
case __lwiperf_start_tcp_client: {
    __lwiperf_start_tcp_client_req *r = (__lwiperf_start_tcp_client_req *)w.req;
    *(r->ret) = __real_lwiperf_start_tcp_client(r->remote_addr, r->remote_port, r->type, r->report_fn, r->report_arg);
    break;
}
case __lwiperf_start_tcp_client_default: {
    __lwiperf_start_tcp_client_default_req *r = (__lwiperf_start_tcp_client_default_req *)w.req;
    *(r->ret) = __real_lwiperf_start_tcp_client_default(r->remote_addr, r->report_fn, r->report_arg);
    break;
}
case __lwiperf_start_tcp_server: {
    __lwiperf_start_tcp_server_req *r = (__lwiperf_start_tcp_server_req *)w.req;
    *(r->ret) = __real_lwiperf_start_tcp_server(r->local_addr, r->local_port, r->report_fn, r->report_arg);
    break;
}
case __lwiperf_start_tcp_server_default: {
    __lwiperf_start_tcp_server_default_req *r = (__lwiperf_start_tcp_server_default_req *)w.req;
    *(r->ret) = __real_lwiperf_start_tcp_server_default(r->report_fn, r->report_arg);
    break;
}
