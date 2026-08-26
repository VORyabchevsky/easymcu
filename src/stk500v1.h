/*!
 *  \file stk500v1.h
 *  \brief Объявление класса для работы с протоколом STK500v1
 *  \author Влад Рябчевский
 *  \date 22.08.2026
 *
 *  Клиентская сторона протокола STK500v1 для взаимодействия с загрузчиком МК. Поддерживаются операции:
 *  - чтение сигнатуры
 *  - запись/чтение/верификация Flash
 *  - запись/чтение/верификация EEPROM
 */

#ifndef STK500V1_H
#define STK500V1_H

#include <cstdint>
#include <vector>
#include <string>
#include "../lib/serialib.h"

/*!
 *  \brief Класс для работы с протоколом STK500v1 по последовательному порту
 *  \author Влад Рябчевский
 *  \version 1.0.0
 *  \date 22.08.2026
 *
 *  Класс, реализующий работу по протоколу STK500v1
 *  Для низкоуровневого доступа к последовательному порту используется передаваемый объект serialib.
 *  \startuml{read_sequence.png} "Процесс чтения прошивки"
 *  participant PC as "EasyMCU"
 *  participant MCU as "Optiboot"
 *
 *  PC->>MCU: DTR сброс
 *  PC->>MCU: STK_GET_SYNC
 *  MCU-->>PC: STK_INSYNC + STK_OK
 *
 *  loop Для каждой страницы памяти
 *      PC->>MCU: STK_LOAD_ADDRESS
 *      MCU-->>PC: STK_INSYNC + STK_OK
 *      PC->>MCU: STK_READ_PAGE
 *      MCU-->>PC: STK_INSYNC + [Data] + STK_OK
 *  end
 *
 *  PC->>MCU: STK_LEAVE_PROGMODE
 *  \enduml
 *
 *  \startuml{write_sequence.png} "Процесс записи прошивки"
 *  participant PC as "EasyMCU"
 *  participant MCU as "Optiboot"
 *
 *  PC->>MCU: DTR сброс
 *  PC->>MCU: STK_GET_SYNC
 *  MCU-->>PC: STK_INSYNC + STK_OK
 *
 *  loop Для каждой страницы памяти
 *      PC->>MCU: STK_LOAD_ADDRESS
 *      MCU-->>PC: STK_INSYNC + STK_OK
 *      PC->>MCU: STK_PROG_PAGE (Data)
 *      MCU-->>PC: STK_INSYNC + STK_OK
 *  end
 *
 *  PC->>MCU: STK_LEAVE_PROGMODE
 *  \enduml
 */
class STK500v1
{
public:
    /*!
     *  Конструктор
     *
     *  \param[in] serialPort ссылка на открытый объект последовательного порта serialib
     */
    explicit STK500v1(serialib &serialPort);

    /*! Деструктор, очевидно  */
    ~STK500v1() = default;

    /*!
     *  Выполнение аппаратного сброса микроконтроллера путём переключения сигнала DTR последовательного порта
     *
     *  \return true если сброс выполнен успешно
     */
    bool resetMCU();

    /*!
     *  Синхронизация с загрузчиком командой `STK_GET_SYNC`.
     *  Должна вызываться после сброса микроконтроллера
     *  перед любыми другими операциями протокола.
     *
     *  \return `true` если получен ожидаемый ответ (`IN_SYNC` + `OK`)
     */
    bool sync();

    /*!
     *  Чтение сигнатуры устройства (команда `STK_READ_SIGN`). Ожидается ответ: `IN_SYNC` + 3 байта сигнатуры + `OK`.
     *
     *  \param[out] sig вектор из 3 байт сигнатуры (например, `1E 93 08`)
     *  \return `true` если сигнатура успешно прочитана
     */
    bool getSignature(std::vector<uint8_t> &sig);

    /*!
     *  Установка адреса в памяти программ (команда `STK_LOAD_ADDRESS`).
     *  Адрес передаётся в словах (значение `byteAddress` делится на 2).
     *
     *  \param[in] byteAddress байтовый адрес в памяти программ
     *  \param[in] isEeprom режим загрузки адреса eeprom или flash. По умолчанию - flash
     *  \return `true` если адрес успешно установлен
     */
    bool loadAddress(uint32_t byteAddress, bool isEeprom = false);

    /*!
     *  Установка адреса в памяти программ (команда `STK_LOAD_ADDRESS`).
     *  Адрес передаётся в словах (значение `byteAddress` делится на 2).
     *
     *  \param[in] size колличество байт для чтения
     *  \param[in] buffer ссылка на вектор для сохранения информации
     *  \param[in] isEeprom режим чтения данных eeprom или flash. По умолчанию - flash
     *  \return `true` если адрес успешно установлен
     */
    bool readPage(uint16_t size, std::vector<uint8_t> &buffer, bool isEeprom = false);

    /*!
     *  Запись страницы памяти программ (команда `STK_PROG_PAGE`)
     *  Перед вызовом необходимо установить адрес через `loadAddress()`.
     *
     *  \param[in] size количество байт в странице
     *  \param[in] data ссылка на данные для записи
     *  \param[in] isEeprom  true для EEPROM
     *  \return `true` если страница успешно записана
     */
    bool progPage(uint16_t size, const std::vector<uint8_t> &data, bool isEeprom = false);

    /*!
     *  Верификация памяти: чтение и сравнение с эталоном
     *  \param[in] expected  ожидаемое содержимое
     *  \param[in] size      размер для проверки в байтах
     *  \param[in] isEeprom  true для EEPROM
     *  \return true если содержимое совпадает
     */
    bool verifyMemory(const std::vector<uint8_t> &expected, uint32_t size, bool isEeprom = false);

    /*!
     *  Выход из режима программирования (команда `STK_LEAVE_PROGMODE`)
     *  Результат выполнения команды не проверяется, т.к. команда не критична для целостности данных.
     *
     *  \return `true`
     */
    bool leaveProgMode();

    /*!
     *  Разбор файла формата HEX и преобразование в бинарный образ
     *  Поддерживаются записи типа 00 (данные), 01 (конец файла) и 04 (расширенный линейный адрес).
     *
     *  \param[in] filename путь к входному HEX-файлу
     *  \param[out] firmware бинарный образ, дополненный до границы страницы
     *  \param[in] pageSize размер страницы для выравнивания
     *  \return `true` если файл успешно разобран и содержит данные
     */
    static bool parseHex(const std::string &filename, std::vector<uint8_t> &firmware, uint16_t pageSize);

    /*!
     *  Сохранение бинарного образа в файл формата Intel HEX
     */
    static bool saveAsHex(const std::string &filename,
                          const std::vector<uint8_t> &data);

    /*!
     *  Сохранение бинарного образа EEPROM в файл формата Intel HEX
     */
    static bool saveEepromAsHex(const std::string &filename,
                                const std::vector<uint8_t> &data);

private:
    /*!
     *  Отправка команды протокола и ожидание ответа
     *  Передаёт байты команды по одному (для корректной обработки бинарных данных содержащих нулевые байты), после чего читает ожидаемое количество байт ответа.
     *
     *  \param[in] cmd тело команды без завершающего байта `CRC_EOP`
     *  \param[out] response принятый ответ от загрузчика
     *  \param[in] expectedLen ожидаемая длина ответа в байтах
     *  \return `true` если принято ожидаемое количество байт
     */
    bool sendCommand(const std::vector<uint8_t> &cmd, std::vector<uint8_t> &response, size_t expectedLen);

    serialib &serial; //!< Ссылка на объект uart интерфейса
    // Константы протокола STK500. Подробнее в AVR061
    static const uint8_t STK_GET_SYNC = 0x30;       //!< Команда синхронизации
    static const uint8_t STK_LOAD_ADDRESS = 0x55;   //!< Установка адреса
    static const uint8_t STK_PROG_PAGE = 0x64;      //!< Запись страницы памяти
    static const uint8_t STK_READ_PAGE = 0x74;      //!< Чтение страницы памяти
    static const uint8_t STK_READ_SIGN = 0x75;      //!< Чтение сигнатуры устройства
    static const uint8_t STK_LEAVE_PROGMODE = 0x51; //!< Выход из режима программирования
    static const uint8_t STK_INSYNC = 0x14;         //!< Маркер синхронизации ответа
    static const uint8_t STK_OK = 0x10;             //!< Маркер успешного завершения
    static const uint8_t CRC_EOP = 0x20;            //!< Завершающий байт команды (конец пакета)
    static const uint8_t MEM_FLASH = 0x46;          //!< Flash
    static const uint8_t MEM_EEPROM = 0x45;         //!< EEPROM
};

#endif // STK500V1_H