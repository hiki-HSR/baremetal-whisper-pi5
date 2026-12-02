// Used by the diagnostic image after the common MK3 kernel declarations.
int BootOutput::Write(const void *data, size_t size)
{
    if (screen)
        screen->Write(data, size);
    if (serial)
        serial->Write(data, size);
    return static_cast<int>(size);
}

void CKernel::BootLine(const char *message)
{
    bootOutput.Write(message, std::strlen(message));
}

bool CKernel::Initialize()
{
    // Use the same framebuffer class, dimensions and interrupt/screen order as MK2.
    const bool interruptsReady = CStdlibApp::Initialize();
    const bool screenReady = mScreen.Initialize();
    if (screenReady)
        bootOutput.screen = &mScreen;

    // Before the framebuffer is available, replay these checkpoints as soon as
    // either output device can display them.
    if (screenReady)
    {
        BootLine("[START] Kernel entry\n[OK] Kernel entry\n");
        BootLine("[START] Screen initialization\n[OK] Screen initialization\n");
        BootLine("[START] UART0 initialization (GPIO14/15, ALT4, 115200 8N1)\n");
    }
    if (!interruptsReady)
    {
        BootLine("[FAIL] Interrupt initialization returned false; UART IRQ unavailable\n");
        return false;
    }
    if (!mSerial.Initialize(115200))
    {
        BootLine("[FAIL] UART0 initialization returned false\n");
        return false;
    }
    mSerial.SetOptions(0);
    bootOutput.serial = &mSerial;
    constexpr char serialHistory[] =
        "[START] Kernel entry\n[OK] Kernel entry\n[START] Screen initialization\n";
    mSerial.Write(serialHistory, sizeof serialHistory - 1);
    if (!screenReady)
    {
        BootLine("[FAIL] Screen initialization returned false\n");
        BootLine("[START] UART0 initialization\n[OK] UART0 initialization\n");
    }
    else
    {
        constexpr char serialScreen[] = "[OK] Screen initialization\n[START] UART0 initialization\n";
        mSerial.Write(serialScreen, sizeof serialScreen - 1);
        BootLine("[OK] UART0 initialization\n");
    }
    BootLine("@MK3 BOOT uart_ready\n");

    if (!mLogger.Initialize(&bootOutput) || !mTimer.Initialize())
    {
        BootLine("[FAIL] Logger or timer initialization returned false\n");
        return false;
    }

    BootLine("[START] USB initialization\n@MK3 BOOT usb_init\n");
    if (!mUSBHCI.Initialize())
    {
        BootLine("[FAIL] USB initialization: CUSBHCIDevice::Initialize returned false\n"
                 "@MK3 FATAL usb_init\n");
        return false;
    }
    BootLine("[OK] USB initialization\n");

    BootLine("[START] FAT mount (USB:)\n");
    const auto mountResult = f_mount(&mFileSystem, "USB:", 1);
    if (mountResult != FR_OK)
    {
        char message[96];
        std::snprintf(message, sizeof message, "[FAIL] FAT mount USB: FRESULT=%u\n",
                      static_cast<unsigned>(mountResult));
        BootLine(message);
        BootLine("@MK3 FATAL usb_mount\n");
        return false;
    }
    BootLine("[OK] FAT mount\n");
    if (!mConsole.Initialize())
    {
        BootLine("[FAIL] Console initialization returned false\n");
        return false;
    }
    CGlueStdioInit(mConsole);

    BootLine("[START] Multicore initialization\n@MK3 BOOT usb_mounted_workers_init\n");
    if (!workers.Initialize())
    {
        BootLine("[FAIL] Multicore initialization: workers.Initialize returned false\n"
                 "@MK3 FATAL workers_init\n");
        return false;
    }
    if (!workers.Verify())
    {
        BootLine("[FAIL] Multicore initialization: workers.Verify returned false\n"
                 "@MK3 FATAL workers_init\n");
        return false;
    }
    BootLine("[OK] Multicore initialization\n");
    return true;
}
