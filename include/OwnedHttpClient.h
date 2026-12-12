#pragma once
#include <HTTPClient.h>
#include "DetachingHttpClient.h"
using OwnedHttpClient = DetachingHttpClient<HTTPClient>;
