#include "NetworkLease.h"
namespace { NetworkLease lease; }
NetworkLease& networkLease() { return lease; }
