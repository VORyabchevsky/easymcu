/*!
 *  \file stk500v1.cpp
 *  \brief Реализация класса для работы с протоколом STK500v1
 *  \author Влад Рябчевский
 *  \date 22.08.2026
 */

#include "stk500v1.h"
#include <iostream>
#include <fstream>
#include <iomanip>
#include <algorithm>
#include <thread>
#include <chrono>
#include <numeric>
#include <sstream>

STK500v1::STK500v1(serialib &serialPort) : serial(serialPort)
{
}

bool STK500v1::sendCommand(const std::vector<uint8_t> &cmd,
                           std::vector<uint8_t> &response,
                           size_t expectedLen)
{
    std::vector<uint8_t> packet = cmd;
    packet.push_back(CRC_EOP);

    // Посимвольная отправка, т.к. бинарники могут содержать 0x00
    for (uint8_t b : packet)
    {
        int wres = serial.writeChar(static_cast<char>(b));
        if (wres < 0)
        {
            std::cerr << "Ошибка записи в порт (символ 0x" << std::hex << static_cast<int>(b) << std::dec << ")\n";
            return false;
        }
    }

    // Посимвольное чтение
    response.clear();
    response.reserve(expectedLen);

    for (size_t i = 0; i < expectedLen; ++i)
    {
        char c;
        int rres = serial.readChar(&c, 1000);
        if (rres == 0)
        {
            std::cerr << "Тайм-аут ожидания ответа (позиция " << i << " из " << expectedLen << ")\n";
            return false;
        }
        if (rres < 0)
        {
            std::cerr << "Ошибка чтения из порта (позиция " << i << ")\n";
            return false;
        }
        response.push_back(static_cast<uint8_t>(c));
    }

    return (response.size() == expectedLen);
}

bool STK500v1::resetMCU()
{
    std::cout << "Перезагрузка микроконтроллера (DTR toggle)...\n";
    serial.clearDTR(); // DTR ---> low
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    serial.setDTR(); // DTR ---> high
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    serial.flushReceiver();
    return true;
}

bool STK500v1::sync()
{
    std::vector<uint8_t> resp;
    if (!sendCommand({STK_GET_SYNC}, resp, 2))
        return false;

    if ((resp[0] != STK_INSYNC) || (resp[1] != STK_OK))
    {
        std::cerr << "Ошибка синхронизации\n";
        return false;
    }
    return true;
}

bool STK500v1::getSignature(std::vector<uint8_t> &sig)
{
    std::vector<uint8_t> resp;
    if (!sendCommand({STK_READ_SIGN}, resp, 5))
        return false;

    if ((resp[0] != STK_INSYNC) || (resp[4] != STK_OK))
    {
        std::cerr << "Ошибка чтения сигнатуры\n";
        return false;
    }

    sig = {resp[1], resp[2], resp[3]};
    return true;
}

bool STK500v1::loadAddress(uint32_t byteAddress, bool isEeprom)
{
    // Для Flash адрес передаётся в словах (деление на 2),
    // для EEPROM — в байтах as is
    uint32_t addr = isEeprom ? byteAddress : (byteAddress / 2);

    uint8_t addrLow = static_cast<uint8_t>(addr & 0xFF);
    uint8_t addrHigh = static_cast<uint8_t>((addr >> 8) & 0xFF);

    std::vector<uint8_t> resp;
    if (!sendCommand({STK_LOAD_ADDRESS, addrLow, addrHigh}, resp, 2))
        return false;

    if ((resp[0] != STK_INSYNC) || (resp[1] != STK_OK))
    {
        std::cerr << "Ошибка установки адреса 0x" << std::hex << byteAddress << "\n";
        return false;
    }
    return true;
}

bool STK500v1::readPage(uint16_t size, std::vector<uint8_t> &buffer, bool isEeprom)
{
    uint8_t memType = isEeprom ? MEM_EEPROM : MEM_FLASH;
    uint8_t sizeHigh = static_cast<uint8_t>((size >> 8) & 0xFF);
    uint8_t sizeLow = static_cast<uint8_t>(size & 0xFF);

    std::vector<uint8_t> resp;
    if (!sendCommand({STK_READ_PAGE, sizeHigh, sizeLow, memType},
                     resp, size + 2))
        return false;

    if ((resp[0] != STK_INSYNC) || (resp.back() != STK_OK))
    {
        std::cerr << "Ошибка чтения страницы\n";
        return false;
    }

    buffer.assign(resp.begin() + 1, resp.end() - 1);
    return true;
}

bool STK500v1::progPage(uint16_t size, const std::vector<uint8_t> &data,
                        bool isEeprom)
{
    uint8_t memType = isEeprom ? MEM_EEPROM : MEM_FLASH;
    uint8_t sizeHigh = static_cast<uint8_t>((size >> 8) & 0xFF);
    uint8_t sizeLow = static_cast<uint8_t>(size & 0xFF);

    std::vector<uint8_t> cmd = {STK_PROG_PAGE, sizeHigh, sizeLow, memType};
    cmd.insert(cmd.end(), data.begin(), data.end());

    std::vector<uint8_t> resp;
    if (!sendCommand(cmd, resp, 2))
        return false;

    if (resp[0] != STK_INSYNC || resp[1] != STK_OK)
    {
        std::cerr << "Ошибка записи страницы \n";
        return false;
    }
    return true;
}

bool STK500v1::leaveProgMode()
{
    std::vector<uint8_t> resp;
    sendCommand({STK_LEAVE_PROGMODE}, resp, 2);
    return true;
}

bool STK500v1::verifyMemory(const std::vector<uint8_t> &expected,
                            uint32_t size, bool isEeprom)
{
    uint16_t pageSize = isEeprom ? 4 : 64;
    for (uint32_t addr = 0; addr < size; addr += pageSize)
    {
        uint16_t readSize = static_cast<uint16_t>(
            std::min(static_cast<uint32_t>(pageSize), size - addr));

        if (!loadAddress(addr, isEeprom))
        {
            std::cerr << "Верификация: ошибка адреса 0x" << std::hex << addr << std::dec << "\n";
            return false;
        }

        std::vector<uint8_t> pageData;
        if (!readPage(readSize, pageData, isEeprom))
        {
            std::cerr << "Верификация: ошибка чтения по адресу 0x" << std::hex << addr << std::dec << "\n";
            return false;
        }

        for (uint16_t i = 0; i < readSize; ++i)
        {
            uint32_t globalAddr = addr + i;
            if (globalAddr < expected.size())
            {
                if (pageData[i] != expected[globalAddr])
                {
                    std::cerr << "Верификация: несовпадение по адресу 0x" << std::hex << globalAddr << std::dec << "\n";
                    return false;
                }
            }
            else
            {
                // допустимо 0xFF
                if (pageData[i] != 0xFF)
                {
                    std::cerr << "Верификация: несовпадение по адресу 0x" << std::hex << globalAddr << std::dec << ": ожидалось 0xFF\n";
                    return false;
                }
            }
        }
    }
    return true;
}

bool STK500v1::parseHex(const std::string &filename,
                        std::vector<uint8_t> &firmware,
                        uint16_t pageSize)
{
    std::ifstream file(filename);
    if (!file.is_open())
    {
        std::cerr << "Не удалось открыть " << filename << "\n";
        return false;
    }

    std::vector<std::pair<uint32_t, uint8_t>> tempData;
    uint32_t baseAddr = 0; //!< Базовый адрес для типов 02/04
    uint32_t maxAddr = 0;
    bool hasData = false;
    bool eofFound = false;

    std::string line;
    int lineNum = 0;

    while (std::getline(file, line))
    {
        ++lineNum;

        // очистка \r
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (line.empty())
            continue;

        if (line[0] != ':')
        {
            std::cerr << "Строка " << lineNum << ": файл должен начинаться с ':'\n";
            return false;
        }

        // минимальная длина 2(длина) + 4(адрес) + 2(тип) + 2(контрольная сумма) = 11
        if (line.size() < 11)
        {
            std::cerr << "Строка " << lineNum << ": слишком короткая";
            return false;
        }

        auto hexToByte = [](const std::string &s, size_t pos) -> int
        {
            if (pos + 2 > s.size())
                return -1;
            std::string sub = s.substr(pos, 2);
            try
            {
                return std::stoi(sub, nullptr, 16);
            }
            catch (...)
            {
                return -1;
            }
        };

        int byteCount = hexToByte(line, 1);
        if (byteCount < 0)
        {
            std::cerr << "Строка " << lineNum << ": ошибка разбора длины записи\n";
            return false;
        }

        int addrHigh = hexToByte(line, 3);
        int addrLow = hexToByte(line, 5);
        int recType = hexToByte(line, 7);

        if (addrHigh < 0 || addrLow < 0 || recType < 0)
        {
            std::cerr << "Строка " << lineNum << ": ошибка разбора адреса или типа записи\n";
            return false;
        }

        uint16_t addr = static_cast<uint16_t>((addrHigh << 8) | addrLow);

        // Проверка контрольной суммы, должно быть 0
        {
            unsigned int checksum = static_cast<unsigned int>(byteCount) + addrHigh + addrLow + recType;

            size_t expectedLen = 9 + byteCount * 2 + 2; // ':' + 2 + 4 + 2 + data + 2(cs)
            if (line.size() < expectedLen)
            {
                std::cerr << "Строка " << lineNum << ": недостаточная длина";
                return false;
            }

            for (int i = 0; i < byteCount; ++i)
            {
                int b = hexToByte(line, 9 + i * 2);
                if (b < 0)
                {
                    std::cerr << "Строка " << lineNum << ": ошибка разбора данных " << i << "\n";
                    return false;
                }
                checksum += static_cast<unsigned int>(b);
            }

            int csByte = hexToByte(line, 9 + byteCount * 2);
            if (csByte < 0)
            {
                std::cerr << "Строка " << lineNum << ": ошибка разбора CRC\n";
                return false;
            }

            checksum += static_cast<unsigned int>(csByte);
            if ((checksum & 0xFF) != 0)
            {
                std::cerr << "Строка " << lineNum << ": CRC не совпала:"
                          << " сумма=0x" << std::hex << (checksum & 0xFF)
                          << ", ожидалось 0" << std::dec << "\n";
                return false;
            }
        }

        switch (recType)
        {
        case 0x00: // Данные
        {
            hasData = true;
            uint32_t fullAddr = baseAddr + addr;
            for (int i = 0; i < byteCount; ++i)
            {
                int b = hexToByte(line, 9 + i * 2);
                uint32_t a = fullAddr + static_cast<uint32_t>(i);
                tempData.push_back({a, static_cast<uint8_t>(b)});
                if (a > maxAddr)
                    maxAddr = a;
            }
            break;
        }
        case 0x01: // Конец файла
            eofFound = true;
            break;

        case 0x02: // расширенный адрес
        {
            if (byteCount < 2)
            {
                std::cerr << "Строка " << lineNum << ": некорректная запись типа 02\n";
                return false;
            }
            int segHigh = hexToByte(line, 9);
            int segLow = hexToByte(line, 11);
            if (segHigh < 0 || segLow < 0)
            {
                std::cerr << "Строка " << lineNum << ": ошибка разбора 02\n";
                return false;
            }
            baseAddr = static_cast<uint32_t>((segHigh << 8) | segLow) << 4;
            break;
        }
        case 0x04: // расширенный адрес
        {
            if (byteCount < 2)
            {
                std::cerr << "Строка " << lineNum << ": некорректная запись типа 04\n";
                return false;
            }
            int linHigh = hexToByte(line, 9);
            int linLow = hexToByte(line, 11);
            if (linHigh < 0 || linLow < 0)
            {
                std::cerr << "Строка " << lineNum << ": ошибка разбора 04\n";
                return false;
            }
            baseAddr = static_cast<uint32_t>((linHigh << 8) | linLow) << 16;
            break;
        }
        case 0x03: // старт адрес
        case 0x05: // старт адрес (линейный?)
            break;

        default:
            std::cerr << "Строка " << lineNum << ": неизвестный тип записи 0x" << std::hex << recType << std::dec << "\n";
            return false;
        }

        if (eofFound)
            break;
    }

    if (!hasData)
    {
        std::cerr << "HEX-файл не содержит данных (тип 00)\n";
        return false;
    }

    // сортировка по адресу и удаление дубликатов
    std::sort(tempData.begin(), tempData.end(),
              [](const std::pair<uint32_t, uint8_t> &a,
                 const std::pair<uint32_t, uint8_t> &b)
              { return a.first < b.first; });

    // дополнение до границы страницы
    size_t paddedLen = ((maxAddr + 1 + pageSize - 1) / pageSize) * pageSize;
    firmware.assign(paddedLen, 0xFF);

    for (const auto &pair : tempData)
    {
        if (pair.first < firmware.size())
            firmware[pair.first] = pair.second;
    }

    return true;
}

bool STK500v1::saveAsHex(const std::string &filename, const std::vector<uint8_t> &data)
{
    std::ofstream file(filename);
    if (!file.is_open())
    {
        std::cerr << "Не удалось создать файл: " << filename << "\n";
        return false;
    }

    file << std::setfill('0') << std::hex << std::uppercase;
    size_t addr = 0;

    while (addr < data.size())
    {
        size_t chunkLen = std::min<size_t>(16, data.size() - addr);
        std::vector<uint8_t> chunk(data.begin() + addr, data.begin() + addr + chunkLen);
        // пропуск пустых блоков
        if (std::all_of(chunk.begin(), chunk.end(), [](uint8_t b)
                        { return b == 0xFF; }))
        {
            addr += 16;
            continue;
        }

        uint32_t checksum = static_cast<uint32_t>(chunkLen) + (addr & 0xFF) + ((addr >> 8) & 0xFF);
        checksum += std::accumulate(chunk.begin(), chunk.end(), static_cast<uint32_t>(0));
        checksum = (0x100 - (checksum & 0xFF)) & 0xFF;

        file << ":" << std::setw(2) << static_cast<int>(chunkLen) << std::setw(4) << addr << "00";
        for (uint8_t b : chunk)
            file << std::setw(2) << static_cast<int>(b);
        file << std::setw(2) << static_cast<int>(checksum) << "\n";

        addr += 16;
    }

    file << ":00000001FF\n";
    return true;
}

bool STK500v1::saveEepromAsHex(const std::string &filename, const std::vector<uint8_t> &data)
{
    std::ofstream file(filename);
    if (!file.is_open())
    {
        std::cerr << "Не удалось создать файл: " << filename << "\n";
        return false;
    }

    file << std::setfill('0') << std::hex << std::uppercase;

    size_t addr = 0;
    while (addr < data.size())
    {
        size_t chunkLen = std::min<size_t>(16, data.size() - addr);
        std::vector<uint8_t> chunk(data.begin() + addr, data.begin() + addr + chunkLen);

        uint32_t checksum = static_cast<uint32_t>(chunkLen) + (addr & 0xFF) + ((addr >> 8) & 0xFF);
        checksum += std::accumulate(chunk.begin(), chunk.end(), static_cast<uint32_t>(0));
        checksum = (0x100 - (checksum & 0xFF)) & 0xFF;

        file << ":" << std::setw(2) << static_cast<int>(chunkLen) << std::setw(4) << addr << "00";
        for (uint8_t b : chunk)
            file << std::setw(2) << static_cast<int>(b);
        file << std::setw(2) << static_cast<int>(checksum) << "\n";
        addr += 16;
    }

    file << ":00000001FF\n";
    return true;
}