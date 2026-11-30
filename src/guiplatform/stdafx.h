#pragma once

#ifdef _WIN32
#	ifndef _WIN32_WINNT
#		define _WIN32_WINNT 0x0501
#	endif
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
#endif

#include <assert.h>

#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <list>
#include <map>
#include <set>
#include <vector>
#include <string>
#include <algorithm>

#include <memory>
#include <unordered_map>
