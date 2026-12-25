#pragma once
// drives_real.cpp: the real floppy and Quick Disk devices behind the
// Settings Drives page (the other harnesses have stand-ins: ../stubs)
#include "fdc.hpp"
#include "qd.hpp"
extern FDCDevice* fdc;
extern QDDevice* qd;
