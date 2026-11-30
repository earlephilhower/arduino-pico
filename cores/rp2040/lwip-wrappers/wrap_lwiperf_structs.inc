// Machine generated (makewrapper.py).  DO NOT EDIT
typedef struct {
    void * lwiperf_session;
} __lwiperf_abort_req;
typedef struct {
    const ip_addr_t * remote_addr;
    u16_t remote_port;
    enum lwiperf_client_type type;
    lwiperf_report_fn report_fn;
    void * report_arg;
    void * *ret;
} __lwiperf_start_tcp_client_req;
typedef struct {
    const ip_addr_t * remote_addr;
    lwiperf_report_fn report_fn;
    void * report_arg;
    void * *ret;
} __lwiperf_start_tcp_client_default_req;
typedef struct {
    const ip_addr_t * local_addr;
    u16_t local_port;
    lwiperf_report_fn report_fn;
    void * report_arg;
    void * *ret;
} __lwiperf_start_tcp_server_req;
typedef struct {
    lwiperf_report_fn report_fn;
    void * report_arg;
    void * *ret;
} __lwiperf_start_tcp_server_default_req;
