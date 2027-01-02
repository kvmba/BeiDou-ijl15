#include "stdafx.h"

// Let the PE loader resolve the original IJL exports before the client starts.
#pragma comment(linker, "/export:ijlErrorStr=2ijl15.ijlErrorStr")
#pragma comment(linker, "/export:ijlFree=2ijl15.ijlFree")
#pragma comment(linker, "/export:ijlGetLibVersion=2ijl15.ijlGetLibVersion")
#pragma comment(linker, "/export:ijlInit=2ijl15.ijlInit")
#pragma comment(linker, "/export:ijlRead=2ijl15.ijlRead")
#pragma comment(linker, "/export:ijlWrite=2ijl15.ijlWrite")
