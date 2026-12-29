/* rpcnsip.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct { RPC_NS_HANDLE LookupContext; RPC_BINDING_HANDLE ProposedHandle; RPC_BINDING_VECTOR *Bindings; } RPC_IMPORT_CONTEXT_P;
typedef RPC_IMPORT_CONTEXT_P *PRPC_IMPORT_CONTEXT_P;
RPCNSAPI RPC_STATUS RPC_ENTRY I_RpcNsGetBuffer( PRPC_MESSAGE );
RPCNSAPI void RPC_ENTRY I_RpcNsRaiseException( PRPC_MESSAGE, RPC_STATUS );
RPCNSAPI RPC_STATUS RPC_ENTRY I_RpcNsSendReceive( PRPC_MESSAGE, RPC_BINDING_VECTOR * );
RPCNSAPI RPC_STATUS RPC_ENTRY I_RpcReBindBuffer( PRPC_MESSAGE );
