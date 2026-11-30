// Machine generated (makewrapper.py).  DO NOT EDIT
extern void __real_lwiperf_abort(void * lwiperf_session);
extern void * __real_lwiperf_start_tcp_client(const ip_addr_t * remote_addr,u16_t remote_port,enum lwiperf_client_type type,lwiperf_report_fn report_fn,void * report_arg);
extern void * __real_lwiperf_start_tcp_client_default(const ip_addr_t * remote_addr,lwiperf_report_fn report_fn,void * report_arg);
extern void * __real_lwiperf_start_tcp_server(const ip_addr_t * local_addr,u16_t local_port,lwiperf_report_fn report_fn,void * report_arg);
extern void * __real_lwiperf_start_tcp_server_default(lwiperf_report_fn report_fn,void * report_arg);
