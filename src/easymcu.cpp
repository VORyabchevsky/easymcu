/*!
 *  \file easymcu.cpp
 *  \brief Утилита командной строки для обновления ПО микроконтроллеров с optiboot
 *  \author Влад Рябчевский
 *  \date 22.08.2026
 *
 *  Программа поддерживает команды:
 *  - info          — чтение сигнатуры устройства
 *  - read          — чтение Flash в файл HEX
 *  - write         — запись HEX во Flash
 *  - verify        — верификация записанной прошивки
 *  - read_eeprom   — чтение EEPROM в файл HEX
 *  - write_eeprom  — запись HEX в EEPROM
 *  - verify_eeprom — верификация EEPROM
 */
#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <algorithm>
#include <iomanip>
#include "../lib/serialib.h"
#include "stk500v1.h"

// Значения по умолчанию
#ifndef APP_NAME
#define APP_NAME "easymcu"
#endif

#ifndef APP_VERSION
#define APP_VERSION "dev-build"
#endif

/*!
 *  \brief Параметры конкретного микроконтроллера. Дополнить по мере расширения, но можно без флага -m
 */
struct McuInfo
{
    const char *name;        //!< Идентификатор для параметра --mcu
    const char *description; //!< Человекочитаемое название
    uint8_t signature[3];    //!< Сигнатура
    uint32_t flashSize;      //!< Размер Flash в байтах
    uint32_t eepromSize;     //!< Размер EEPROM в байтах
    uint16_t flashPage;      //!< Размер страницы Flash в байтах
    uint16_t eepromPage;     //!< Размер страницы EEPROM в байтах
};

//! Таблица известных микроконтроллеров
static const McuInfo kKnownMcu[] =
    {
        {
            "k1946vm014",
            "К1946ВМ014 (совместим с ATmega8535)",
            {0x1E, 0x93, 0x08},
            8192, // Flash 8 Кбайт
            512,  // EEPROM 512 байт
            64,   // Страница Flash 64 байта (32 слова)
            4     // Страница EEPROM 4 байта
        }};

static const size_t kKnownMcuCount = sizeof(kKnownMcu) / sizeof(kKnownMcu[0]);

/*!
 *  Поиск микроконтроллера
 *  \param[in]  name   имя из параметра --mcu
 *  \param[out] info   заполняется при успешном поиске
 *  \return true если найдено
 */
static bool findMcu(const std::string &name, McuInfo &info)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    for (size_t i = 0; i < kKnownMcuCount; ++i)
    {
        std::string id = kKnownMcu[i].name;
        std::transform(id.begin(), id.end(), id.begin(), ::tolower);
        if (lower == id)
        {
            info = kKnownMcu[i];
            return true;
        }
    }
    return false;
}

/*! Вывод версии  */
void printVersion()
{
    std::cout << APP_NAME << " version " << APP_VERSION << std::endl;
}

/*! Вывод короткой справки */
static void printHelp(const char *progName)
{
    std::cout
        << "Использование: " << progName << " [опции] <команда>\n\n"
        << "Опции:\n"
        << "  -p, --port <порт>       Serial порт (например, /dev/cu.usbserial-...)\n"
        << "  -b, --baud <скорость>   Скорость передачи, по умолчанию 115200\n"
        << "      --skip-verify       Пропустить верификацию после записи\n"
        << "  -m, --mcu <чип>         Указать чип. Доступные:\n";

    for (size_t i = 0; i < kKnownMcuCount; ++i)
    {
        std::cout << "                            "
                  << std::left << std::setw(16) << kKnownMcu[i].name
                  << " " << kKnownMcu[i].description << "\n";
    }

    std::cout
        << "  -e, --eeprom            Работать с EEPROM вместо Flash\n"
        << "  -s, --size <размер>     Переопределить размер памяти (байт)\n"
        << "\n"
        << "Команды:\n"
        << "  info                    Прочитать сигнатуру устройства\n"
        << "  read -o <файл>          Прочитать память в HEX файл\n"
        << "  write <файл>            Записать HEX файл в память\n"
        << "  verify <файл>           Верифицировать содержимое памяти\n"

        << "\n"
        << "Примеры:\n"
        << "  " << progName << " -p /dev/ttyUSB0 -m k1946vm014 info\n"
        << "  " << progName << " -p /dev/ttyUSB0 -m k1946vm014 read -o fw.hex\n"
        << "  " << progName << " -p /dev/ttyUSB0 -m k1946vm014 write fw.hex\n"
        << "  " << progName << " -p /dev/ttyUSB0 -m k1946vm014 verify fw.hex\n"
        << "  " << progName << " -p /dev/ttyUSB0 -m k1946vm014 write fw.hex --skip-verify\n"
        << "  " << progName << " -p /dev/ttyUSB0 -e read_eeprom -o eeprom.hex\n"
        << "  " << progName << " -p /dev/ttyUSB0 -e write_eeprom eeprom.hex\n";
}

/*!
 *  Проверка сигнатуры микроконтроллера
 *  \return true если сигнатура совпадает или чип не указан
 */
static bool checkSignature(STK500v1 &loader, const McuInfo *mcu)
{
    if (!loader.sync())
    {
        std::cerr << "Не удалось синхронизироваться с загрузчиком.\n";
        return false;
    }

    std::vector<uint8_t> sig;
    if (!loader.getSignature(sig))
    {
        std::cerr << "Не удалось прочитать сигнатуру.\n";
        return false;
    }

    std::cout << "Сигнатура устройства: "
              << std::hex << std::setw(2) << std::setfill('0')
              << static_cast<int>(sig[0]) << " "
              << std::setw(2) << static_cast<int>(sig[1]) << " "
              << std::setw(2) << static_cast<int>(sig[2])
              << std::dec << std::setfill(' ') << "\n";

    if (mcu == nullptr)
    {
        std::cout << "Чип не указан. Используйте -m для проверки сигнатуры.\n";
        return true;
    }

    if (sig.size() < 3)
    {
        std::cerr << "Сигнатура менее 3 байт.\n";
        return false;
    }

    if (sig[0] != mcu->signature[0] ||
        sig[1] != mcu->signature[1] ||
        sig[2] != mcu->signature[2])
    {
        std::cerr << "Ошибка: сигнатура не соответствует "
                  << mcu->description << "\n"
                  << "Ожидалось: "
                  << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<int>(mcu->signature[0]) << " "
                  << std::setw(2) << static_cast<int>(mcu->signature[1]) << " "
                  << std::setw(2) << static_cast<int>(mcu->signature[2])
                  << std::dec << std::setfill(' ') << "\n";
        return false;
    }

    std::cout << "Определено как: " << mcu->description << "\n";
    return true;
}

/*! Основной рабочий цикл */
int main(int argc, char *argv[])
{
    std::string port = "";
    std::string mcuName = "";
    std::string command = "";
    std::string inputFile = "";
    std::string outputFile = "";
    int baudrate = 115200;
    bool useEeprom = false;
    bool skipVerify = false;
    uint32_t sizeOverride = 0;

    printVersion();

    for (int i = 1; i < argc; ++i) // разбор аргументов
    {
        std::string arg = argv[i];

        if (arg == "-p" || arg == "--port")
        {
            if (i + 1 < argc)
                port = argv[++i];
        }
        else if (arg == "-b" || arg == "--baud")
        {
            if (i + 1 < argc)
                baudrate = std::stoi(argv[++i]);
        }
        else if (arg == "-m" || arg == "--mcu")
        {
            if (i + 1 < argc)
                mcuName = argv[++i];
        }
        else if (arg == "-e" || arg == "--eeprom")
        {
            useEeprom = true;
        }
        else if (arg == "-o" || arg == "--output")
        {
            if (i + 1 < argc)
                outputFile = argv[++i];
        }
        else if (arg == "-s" || arg == "--size")
        {
            if (i + 1 < argc)
                sizeOverride = static_cast<uint32_t>(std::stoul(argv[++i]));
        }
        else if (arg == "info" || arg == "read" || arg == "write" || arg == "verify")
        {
            command = arg;
        }
        else if ((command == "write" || command == "verify") && inputFile.empty())
        {
            inputFile = arg;
        }
        else if (arg == "--skip-verify")
        {
            skipVerify = true;
        }
        else
        {
            std::cerr << "Ошибка аргумента: " << arg << "\n";
            printHelp(argv[0]);
            return 1;
        }
    }

    if (port.empty() || command.empty())
    {
        printHelp(argv[0]);
        return 1;
    }

    if ((command == "read") && outputFile.empty())
    {
        std::cerr << "Для команды " << command << " необходимо указать -o <путь_к_файлу>.\n";
        return 1;
    }

    if ((command == "write" || command == "verify") && inputFile.empty())
    {
        std::cerr << "Для команды " << command << " необходимо указать <путь_к_файлу>.\n";
        return 1;
    }

    //  поиск мк
    McuInfo mcuInfo;
    const McuInfo *mcu = nullptr;

    if (!mcuName.empty())
    {
        if (!findMcu(mcuName, mcuInfo))
        {
            std::cerr << "Неизвестный чип: '" << mcuName << "'\n";
            std::cerr << "Доступные чипы:\n";
            for (size_t i = 0; i < kKnownMcuCount; ++i)
                std::cerr << "  " << kKnownMcu[i].name
                          << "  (" << kKnownMcu[i].description << ")\n";
            return 1;
        }
        mcu = &mcuInfo;
    }

    //  запуск serial
    serialib serialPort;
    if (serialPort.openDevice(port.c_str(), baudrate) != 1)
    {
        std::cerr << "Ошибка порта: " << port << "\n";
        return 1;
    }

    STK500v1 loader(serialPort);
    bool success = false;

    //  Определение размеров памяти
    uint32_t flashSize = mcu ? mcu->flashSize : 8192;
    uint32_t eepromSize = mcu ? mcu->eepromSize : 512;
    uint16_t flashPage = mcu ? mcu->flashPage : 64;
    uint16_t eepromPage = mcu ? mcu->eepromPage : 4;

    uint32_t memSize = useEeprom ? eepromSize : flashSize;
    uint16_t pageSize = useEeprom ? eepromPage : flashPage;

    if (sizeOverride > 0)
        memSize = sizeOverride;

    // info
    if (command == "info")
    {
        loader.resetMCU();
        success = checkSignature(loader, mcu);
        loader.leaveProgMode();
    }
    // read
    else if (command == "read")
    {
        loader.resetMCU();
        if (!checkSignature(loader, mcu))
        {
            loader.leaveProgMode();
            serialPort.closeDevice();
            return 1;
        }

        const char *memName = useEeprom ? "EEPROM" : "Flash";
        std::cout << "Чтение " << memName << " (" << memSize << " байт)...\n";

        std::vector<uint8_t> result;
        bool readOk = true;

        for (uint32_t addr = 0; addr < memSize; addr += pageSize)
        {
            uint16_t readSize = static_cast<uint16_t>(
                std::min(static_cast<uint32_t>(pageSize), memSize - addr));

            if (!loader.loadAddress(addr, useEeprom))
            {
                std::cerr << "\nОшибка установки 0x" << std::hex << addr << std::dec << "\n";
                readOk = false;
                break;
            }

            std::vector<uint8_t> pageData;
            if (!loader.readPage(readSize, pageData, useEeprom))
            {
                std::cerr << "\nОшибка чтения страницы  0x" << std::hex << addr << std::dec << "\n";
                readOk = false;
                break;
            }

            result.insert(result.end(), pageData.begin(), pageData.end());

            std::cout << "\rПрочитано: " << (addr + readSize) << " / " << memSize << " байт"
                      << std::flush;
        }
        std::cout << "\n";

        if (readOk)
        {
            std::cout << "Сохранение в HEX файл...\n";
            bool saved = false;

            if (useEeprom)
                saved = STK500v1::saveEepromAsHex(outputFile, result);
            else
                saved = STK500v1::saveAsHex(outputFile, result);

            if (saved)
            {
                std::cout << "Успешно сохранено в " << outputFile << "\n";
                success = true;
            }
        }

        loader.leaveProgMode();
    }

    //  write
    else if (command == "write")
    {
        std::vector<uint8_t> firmware;
        if (!STK500v1::parseHex(inputFile, firmware, pageSize))
        {
            std::cerr << "Не удалось прочитать HEX файл.\n";
            serialPort.closeDevice();
            return 1;
        }

        std::cout << "Размер: " << firmware.size() << " байт\n";
        loader.resetMCU();
        if (!checkSignature(loader, mcu))
        {
            loader.leaveProgMode();
            serialPort.closeDevice();
            return 1;
        }

        const char *memName = useEeprom ? "EEPROM" : "Flash";
        std::cout << "Запись в " << memName << "...\n";

        size_t totalPages = (firmware.size() + pageSize - 1) / pageSize;
        std::cout << "Всего страниц для записи (по " << pageSize << " байт): " << totalPages << "\n";

        bool writeOk = true;
        for (size_t pageNum = 0; pageNum < totalPages; ++pageNum)
        {
            uint32_t startByte = pageNum * pageSize;
            uint32_t endByte = std::min(startByte + pageSize, static_cast<uint32_t>(firmware.size()));
            std::vector<uint8_t> pageData(firmware.begin() + startByte, firmware.begin() + endByte);

            // до полного размера
            if (pageData.size() < pageSize)
                pageData.resize(pageSize, 0xFF);

            if (!loader.loadAddress(startByte, useEeprom))
            {
                std::cerr << "\nОшибка установки адреса " << pageNum << "\n";
                writeOk = false;
                break;
            }

            if (!loader.progPage(static_cast<uint16_t>(pageData.size()),
                                 pageData, useEeprom))
            {
                std::cerr << "\nОшибка записи страницы " << pageNum << "\n";
                writeOk = false;
                break;
            }

            std::cout << "\rЗапись: " << (pageNum + 1) << " / " << totalPages << " страниц" << std::flush;
        }
        std::cout << "\n";

        if (writeOk && !skipVerify)
        {
            std::cout << "\nВерификация записанных данных...\n";

            loader.resetMCU(); // Повторный сброс и синхронизация перед верификацией

            if (!loader.sync())
            {
                std::cerr << "Ошибка синхронизации при верификации.\n";
                success = false;
            }
            else
            {
                if (loader.verifyMemory(firmware,
                                        static_cast<uint32_t>(firmware.size()),
                                        useEeprom))
                {
                    std::cout << "Верификация прошла успешно!\n";
                    success = true;
                }
                else
                {
                    std::cerr << "Верификация НЕ пройдена.\n";
                    success = false;
                }
            }
        }
        else if (writeOk && skipVerify)
        {
            std::cout << "Верификация пропущена (--skip-verify).";
        }

        loader.leaveProgMode();
    }
    // verify
    else if (command == "verify")
    {
        std::vector<uint8_t> firmware;
        if (!STK500v1::parseHex(inputFile, firmware, pageSize))
        {
            std::cerr << "Не удалось прочитать HEX файл.\n";
            serialPort.closeDevice();
            return 1;
        }

        std::cout << "Размер для верификации: " << firmware.size() << " байт\n";

        loader.resetMCU();
        if (!checkSignature(loader, mcu))
        {
            loader.leaveProgMode();
            serialPort.closeDevice();
            return 1;
        }

        const char *memName = useEeprom ? "EEPROM" : "Flash";
        std::cout << "Верификация " << memName << "...\n";

        if (loader.verifyMemory(firmware, static_cast<uint32_t>(firmware.size()), useEeprom))
        {
            std::cout << "Верификация прошла успешно\n";
            success = true;
        }
        else
        {
            std::cerr << "Верификация не пройдена :(\n";
        }
        loader.leaveProgMode();
    }

    serialPort.closeDevice();
    return success ? 0 : 1;
}