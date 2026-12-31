# Core 1 (device_main1: boot, then listen_loop and the bus handlers): the
# indirect-call model and the paths, for stack_depth.py. Sums include
# device_main1's and listen_loop's own frames.
LENIENT = True
IGNORE_RE = [
    r'^(_etoa|_ftoa)$',                       # float printf: no %f/%e on these paths
    r'__cxa_|_Unwind|__throw_|terminate|^abort$|^raise$|__gnu_cxx::__verbose|logic_error|bad_alloc|__gxx_personality|bad_function_call',
    r'^panic$|^__assert_func$|^_exit$|hard_assertion_failure|^panic_unsupported$|^halt\(',
]
DEVS = r'^(non-virtual thunk to )?(UnicardDevice|FDCDevice|QDDevice|RamDisk|PicoRD|SRamDisk|SN76489Device|CTCDevice|MZDevice)::'
BSFAM = r'^(ByteSource|FileSource|CachedSource|FDCDirSource|QDDirSource|RamSourceImpl<\w+>|Mzf2SramFileSource|Mzf2SramRamSource)$'
DEVFAM = r'^(UnicardDevice|FDCDevice|QDDevice|RamDisk|PicoRD|SRamDisk|SN76489Device|CTCDevice|MZDevice)$'
# vtable calls: which class family a caller's virtual calls go to
VFAM = [
    (r'^(FDCDevice|QDDevice|RamDisk|PicoRD|SRamDisk|CowDisk|CowImage|CowStore|CachedSource|FDCDirSource|QDDirSource|Mzf2Sram\w+|FileSource|UnicardDevice(?!::draft(Drop|Level)))::|^std::(unique_ptr|default_delete)|^cow_|ByteSourceFactory|^card_|namespace\)::(state|apply|keep|eject|revert)\(char const\*, bool', BSFAM),
    (r'^MZDeviceManager::|^device_main1|^boot_devices|^listen_loop|^card_|^UnicardDevice::', DEVFAM),
]
VQ = r'^(FDCDevice|QDDevice)::'
IND = [
    (r'^ini_check|namespace\)::(check|path_stat)', [r'^stat_cb']),
    # Settings: a page's rows go to a sink; the SRAM card's page runs the base
    # builder with a sink of its own
    (r'^srpage::build', [r'^form::build_here\(', r'^UnicardDevice::formSink\(', r'^form::find_sink\(']),
    (r'^srpage::hold_sink', [r'^UnicardDevice::formSink\(', r'^form::find_sink\(']),
    (r'^form::build_here|^form::build_ini|^form::info|^form::SoundPage', [r'^UnicardDevice::formSink\(', r'^form::find_sink\(', r'^srpage::hold_sink\(']),
    (r'^updpage::build', [r'^UnicardDevice::formSink\(', r'^form::find_sink\(', r'^updpage::find\(']),
    (r'^(form::menu_page|rdpage|srpage|cfgpage|updpage|rxpage|form)::', [r'^UnicardDevice::formSink\(', r'^form::find_sink\(']),
    # Settings/Drives: the running drives (setup_drives_live.cpp), and the sink
    (r'^drives::applied', [r'namespace\)::(state|apply)\(char const\*, bool']),
    (r'^drives::saved', [r'namespace\)::(state|keep)\(char const\*, bool']),
    (r'^drives::discarded', [r'namespace\)::(eject|revert)\(char const\*, bool']),
    (r'^drives::(build|describe|drive_row|off_row|plan)', [r'namespace\)::state\(char const\*, bool', r'^UnicardDevice::formSink\(', r'^form::find_sink\(']),
    (r'^flash_fs_write_FAT_sector$', [r'^cow_remap_hook']),
    (r'^flash_fs_trim_FAT_sectors$', [r'^cow_trim_hook']),
    (r'^CowStore::', [r'^CowImage::io(Write|Sync|Now)\(']),
    (r'^CowImage::|^CowDisk::', [r'^cow_now_us', r'^CowImage::io(Write|Sync|Now)\(']),
    (r'^cow_resolve_file', [r'^flash_fs_map_entry$']),
    (r'^UnicardDevice::onParamsComplete', [r'::setAudioLevel\(']),
    (r'^listen_loop', [r'^(UnicardDevice::(readStatus|readData|writeCmd|writeData)|PicoRD::(read|write)\w+|RamDisk::(read|write|reset)\w+|QDDevice::(readByte|writeByte)|SRamDisk::\w+Port|CTCDevice::write\w*Port|SN76489Device::writeData|FDCDevice::(Read|Write)Thunk|multi(Read|Write)Thunk)\(MZDevice']),
    (r'^MZDeviceManager::(handleRead|handleWrite)', [r'^(UnicardDevice::(readStatus|readData|writeCmd|writeData)|PicoRD::(read|write)\w+|RamDisk::(read|write|reset)\w+|QDDevice::(readByte|writeByte)|SRamDisk::\w+Port|CTCDevice::write\w*Port|SN76489Device::writeData|FDCDevice::(Read|Write)Thunk)\(MZDevice']),
    # CachedSource fetch/store callbacks
    (r'^CachedSource::', [r'^FileSource::(fetch|store)\w*\(', r'^FDCDirSource::(fetch|store)\(', r'^QDDirSource::(fetch|store)\(', r'^Mzf2SramFileSource::\w*(fetch|store)\w*\(']),
    (r'^MZDeviceManager::createDevice|_M_invoke', [r'_M_invoke', r'^create_\w+Device\(|^create_(PicoRD|RamDisk|SRamDisk)\(']),
    # SD card driver (SPI type) and its SPI layer
    (r'^disk_initialize$', [r'^sd_card_spi_init$']),
    (r'^disk_read$', [r'^sd_read_blocks$']),
    (r'^disk_write$', [r'^sd_write_blocks$']),
    (r'^disk_ioctl$', [r'^sd_spi_sectors$', r'^sd_sync$']),
    # core_stack_call_borrowed's direct call: the fallback when the heap already
    # reaches into the region - the whole parse on the caller's (core) stack
    (r'^core_stack_call_borrowed$', [r'^ini_load\(']),
    # iniparser reports syntax errors and failed allocations through a callback
    (r'^iniparser_', [r'^default_error_callback$']),
    # qsort comparator
    (r'^qsort$', [r'sortrec_compare']),
]
LEAF_IND = [
    # the firmware signature: no random numbers in a verification (f_rng is
    # NULL); the bit counting goes into the boot ROM
    r'^mbedtls_|^__wrap___(clz|ctz)',
    # call_on_stack is where the stack changes: the borrowed stack is a root of
    # its own ('boot: ini parse, on the borrowed stack')
    r'^call_on_stack$|^create_\w+\(|^default_error_callback$',   # (its bx is a variadic return)
    r'^flash_range_|^flash_enable_xip|^__wrap_(printf|puts|vprintf|snprintf|sprintf|putchar)$|^error_message_printf$|popcount|^__ssvf|^sscanf$|_mbrtowc_r|parse_quoted|_M_invoke|^MZDevice::applyBasePort',
    r'^stdio_put_string$|^stdio_flush$|^__wrap_putchar$|^stdio_out_chars',   # device mode: no stdio driver registered
    r'_vsnprintf|^_out_|^__sfvwrite_r$|^__sflush_r$|^_fflush_r$|^_vfprintf_r$|^_vfiprintf_r$|^__s\w*printf|^_fwalk',
    r'^__aeabi_|^__wrap___aeabi|^mem(cpy|set)|^__wrap_mem|veneer$',
    r'^mutex_|^recursive_mutex|^best_effort_wfe|^alarm_pool|^sleep_',
    r'^(dictionary_|iniparser_)',
    r'namespace\)::line\(char\*',          # its bx is a variadic return
]

BOOT = 'device_main1>boot_devices' if any(f.startswith('boot_devices') for f in FUNCS) else 'device_main1'
BOOTF = BOOT.split('>')[-1]
B = 'device_main1>listen_loop'
UW = B + '>UnicardDevice::writeData>UnicardDevice::onParamByte>UnicardDevice::onParamsComplete'
UC = B + '>UnicardDevice::writeCmd>UnicardDevice::doCommand'
FM = UW + '>UnicardDevice::cmdForm'
NOERR = [r'^error_message_printf$']
NF=[r'^FDCDirSource::']; NQ=[r'^QDDirSource::']; NS=[r'^Mzf2Sram']; LN=[r'^two_way_long_needle$']   # strstr with a needle of 32+ chars: none here (net_json.hpp keys are short)
INI = [r'^iniparser_load$']
def P(label, chain, **kw):
    kw.setdefault('ignore', [])
    return (label, chain, kw)
FDCX = NQ + NS          # what an FDC path cannot reach
QDX  = NF + NS
RDX  = NF + NQ + NS     # ramdisk / pico_rd: files, RAM, cow
SRX  = NF + NQ
SETF = 'FDCDevice::setDriveContent(unsigned char, char const*)'
PATHS = [
] + ([
    P('boot: ini parse (iniparser_load), all on the core stack', 'device_main1>iniparser_load'),
] if BOOT == 'device_main1' else [
    P('boot: ini parse, what stays on the core stack', BOOT + '>core_stack_call_borrowed', cut=[(r'^core_stack_call_borrowed$', r'^ini_load\(')]),
    P('boot: ini parse, on the borrowed 12 KB stack (of 12288)', 'ini_load'),
    P('boot: ini parse, FALLBACK (heap within 12 KB of its end: all on the core stack)', BOOT + '>core_stack_call_borrowed'),
]) + [
    P('boot: mount_devices', BOOT + '>mount_devices'),
    P('boot: f_stat of the ini', BOOT + '>f_stat'),
    P('boot: [menu] keys (iniparser_getseckeys)', BOOT + '>iniparser_getseckeys'),
    P('boot: createDevice', BOOT + '>MZDeviceManager::createDevice'),
    P('boot: fdc readConfig (image or folder mounts)', BOOT + '>FDCDevice::readConfig', ignore=FDCX),
    P('boot: qd readConfig (image or folder mount)', BOOT + '>QDDevice::readConfig', ignore=QDX),
    P('boot: ramdisk readConfig (file, cow)', BOOT + '>RamDisk::readConfig', ignore=RDX),
    P('boot: pico_rd readConfig (creates image file)', BOOT + '>PicoRD::readConfig', ignore=RDX),
    P('boot: sramdisk readConfig', BOOT + '>SRamDisk::readConfig', ignore=SRX),
    P('boot: unicard readConfig', BOOT + '>UnicardDevice::readConfig'),
    P('boot: ctc / psg readConfig', BOOT, cut=[(r'^' + BOOTF, r'^(?!CTCDevice::readConfig|SN76489Device::readConfig).*')]),
    P('uc: status read', B + '>UnicardDevice::readStatus', ignore=LN),
    P('uc: data read (stream, async cloud finish, COPY write)', B + '>UnicardDevice::readData', ignore=LN),
    P('uc: command byte (immediate commands)', UC, ignore=LN),
    P('uc: OPEN', UW + '>UnicardDevice::cmdOpen'),
    P('uc: READDIR', UW + '>UnicardDevice::cmdReaddir'),
    P('uc: FDDMOUNT floppy, old folder commits (worst)', UW + '>UnicardDevice::cmdFddMount>' + SETF, ignore=FDCX),
    P('uc: FDDMOUNT floppy, mount only', UW + '>UnicardDevice::cmdFddMount>' + SETF, ignore=FDCX + [r'^FDCDirSource::commit\(']),
    P('uc: FDDMOUNT quick disk', UW + '>UnicardDevice::cmdFddMount>QDDevice::setDriveContent', ignore=QDX),
    P('uc: SETCONFIG (ini rewrite)', UW + '>UnicardDevice::cmdSetConfig'),
    P('uc: INICHECK (the check before a restart)', UC + '>UnicardDevice::cmdIniCheck'),
    P('uc: INICHECK, the pages\' RAM verdict', UC + '>UnicardDevice::cmdIniCheck>ini_check_run>rdpage::ram_verdicts'),
    P('form: all of FORM 0xB2', FM),
    P('form: page list, first opening (WiFi password scrambled, two ini rewrites)', FM + '>UnicardDevice::convertWifiPassword', opt=True),
    P('form: file picker window', FM + '>UnicardDevice::cmdFormDir'),
    P('form: rows/field, built-in pages', FM + '>form::build>form::build_here'),
    P('form: rows/field, Drives', FM + '>form::build>drives::build'),
    P('form: rows/field, RAM disks', FM + '>form::build>rdpage::build'),
    P('form: rows/field, SRAM card', FM + '>form::build>srpage::build'),
    P('form: rows/field, Menu', FM + '>form::build>form::menu_page::build'),
    P('form: SET decided, built-in pages', FM + '>form::plan>form::plan_here'),
    P('form: SET decided, Drives', FM + '>form::plan>drives::plan'),
    P('form: SET decided, RAM disks', FM + '>form::plan>rdpage::plan'),
    P('form: SET decided, SRAM card', FM + '>form::plan>srpage::plan'),
    P('form: SET decided, Menu', FM + '>form::plan>form::menu_page::plan'),
    P('form: SET decided, Menu power-on (guard_image)', FM + '>form::plan>srpage::guard_image'),
    P('form: SET written (ini rewrite)', FM + '>UnicardDevice::applyConfig'),
    P('form: SET written, WiFi password scrambled', FM + '>UnicardDevice::applyConfig>UnicardDevice::storeWifiPassword', opt=True),
    P('form: SET moves a line (Menu)', FM + '>UnicardDevice::formMove'),
    P('form: SET applied live, Drives (floppy or QD, old folder commits)', FM + '>drives::applied'),
    P('form: SET applied live, mount only', FM + '>drives::applied', ignore=[r'^FDCDirSource::commit\(']),
    P('form: SAVE (the draft into the file)', UW + '>UnicardDevice::cmdDraft>UnicardDevice::draftSave'),
    P('form: Config, previous / default settings loaded', FM + '>UnicardDevice::draftConfig'),
    P('form: rows/field, firmware update', FM + '>form::build>updpage::build'),
    P('form: SET firmware file (all: check, download)', FM + '>UnicardDevice::updateSet'),
    P('form: SET firmware, a piece downloaded', FM + '>UnicardDevice::updateSet>fwup::Fetch::step'),
    P('form: rows/field, receive files', FM + '>form::build>rxpage::build'),
    P('form: SET receive files (all)', FM + '>UnicardDevice::receiveSet'),
    P('form: SET receive files, a piece', FM + '>UnicardDevice::receiveSet>rx::poll'),
    P('form: SET firmware, a step of the signature', FM + '>UnicardDevice::updateSet>fwup::Session::step>fwsig::Verify::step'),
    P('form: DISCARD (drives mounted again, old folder commits)', UW + '>UnicardDevice::cmdDraft>UnicardDevice::draftDrop'),
    P('uc: INI', UW + '>UnicardDevice::cmdIni'),
    P('uc: COPY', UW + '>UnicardDevice::cmdCopy'),
    P('uc: WIFISET', UW + '>UnicardDevice::cmdWifiSet'),
    P('uc: CHDIR', UW + '>UnicardDevice::cmdChdir'),
    P('uc: MKDIR / UNLINK / RENAME', UW, cut=[(r'^UnicardDevice::onParamsComplete', r'^(?!f_mkdir|f_unlink|f_rename).*')]),
    P('uc: all parameter commands', UW, ignore=LN),
    P('fdc: read port (read sector, refill, commit)', B + '>FDCDevice::ReadThunk', ignore=FDCX),
    P('fdc: write port (write sector/track, flush, commit)', B + '>FDCDevice::WriteThunk', ignore=FDCX),
    P('fdc: write port, image file only', B + '>FDCDevice::WriteThunk', ignore=FDCX + NF),
    P('qd: read', B + '>QDDevice::readByte', ignore=QDX),
    P('qd: write (save engine)', B + '>QDDevice::writeByte', ignore=QDX),
    P('ramdisk: handlers', B, cut=[(r'^listen_loop', r'^(?!RamDisk::).*')], ignore=RDX),
    P('pico_rd: handlers', B, cut=[(r'^listen_loop', r'^(?!PicoRD::).*')], ignore=RDX),
    P('sramdisk: handlers', B, cut=[(r'^listen_loop', r'^(?!SRamDisk::).*')], ignore=SRX),
    P('psg/ctc: handlers', B, cut=[(r'^listen_loop', r'^(?!SN76489Device::|CTCDevice::).*')]),
    P('reset: card_restart_now (Settings restart)', B + '>card_restart_now', ignore=LN),
    P('reset: flushAll', B + '>MZDeviceManager::flushAll', ignore=LN),
    P('reset: the draft dropped', B + '>MZDeviceManager::softResetAll>UnicardDevice::softReset>UnicardDevice::draftDrop', cut=[(r'^UnicardDevice::draftDrop', r'^drives::discarded')]),
    P('reset: softResetAll', B + '>MZDeviceManager::softResetAll', ignore=LN),
    P('core 1: deepest of everything after boot', B, ignore=LN),
]
# opt: functions only some builds have (the scrambled password: Pico W)
PATHS = [(l, c, {k: v for k, v in kw.items() if k != 'opt'}) for (l, c, kw) in PATHS
         if not kw.get('opt') or any(f.startswith(c.split('>')[-1]) for f in FUNCS)]
import os

# The web's jobs: core 1 does them inside the IDLE command (web_job.hpp), and
# Setup's forms for the browser run the FORM command's own code from there
# (unicard_web.cpp webForm) - the same work as the Z80's FORM, entered some
# 230 bytes deeper. (The rows 'uc: command byte' and 'deepest of everything'
# above also follow FORM -> Receive's poll -> a job -> a form job, a chain
# the code refuses at run time: these rows are the ones to read.)
ID = UC + '>UnicardDevice::webJobSlice>wj::core1_idle'
WF = ID + '>wjdev::form>UnicardDevice::webForm>UnicardDevice::webFormRun'
WFM = WF + '>UnicardDevice::cmdForm'
PATHS += [
    P('idle: Setup form, a Drives row mounts (old folder commits: worst)', WFM + '>drives::applied'),
    P('idle: Setup form, a Drives row mounts (mount only)', WFM + '>drives::applied', ignore=[r'^FDCDirSource::commit\(']),
    P('idle: Setup form, a key written', WFM + '>UnicardDevice::applyConfig'),
    P('idle: Setup form, DISCARD (drives put back)', WF + '>UnicardDevice::cmdDraft>UnicardDevice::draftDrop'),
    P('idle: Setup form, SAVE', WF + '>UnicardDevice::cmdDraft>UnicardDevice::draftSave'),
    P('idle: Setup form, the check before SAVE', ID + '>wjdev::form>UnicardDevice::webForm>UnicardDevice::cmdIniCheck'),
    # (rows are read: the page Receive's SET, with its poll, is not on this path)
    P('idle: Setup form, every row of a page', ID + '>wjdev::fields>UnicardDevice::webFields', ignore=[r'^UnicardDevice::(receiveSet|updateSet|draftConfig|applyConfig|formMove)', r'^drives::applied']),
    P('idle: the web password stored', ID + '>wjdev::web_password'),
]

if os.environ.get('STACK_NOERR'):   # without the SD driver's error report (a 288-byte frame + vsnprintf)
    PATHS = [(l, c, {**k, 'ignore': k.get('ignore', []) + NOERR}) for (l, c, k) in PATHS]
