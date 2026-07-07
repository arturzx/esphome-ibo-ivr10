# IBO IVR-10 (and other brands of OEM Wasinex VFA-10 VFDs) dla ESPHome

Język: Polski | [English](README.en.md)

![Dashboard IBO IVR-10](docs/images/screenshot.png)

Kompatybilne urządzenia, na przykład niektóre warianty OEM z rodziny Wasinex VFA-10, mogą występować w dwóch wariantach komunikacji RS485: z publicznym protokołem Modbus albo z wewnętrznym protokołem pracy grupowej pomp. Ten komponent jest przeznaczony do odczytu parametrów z urządzenia z firmware do pracy grupowej i działa przez udawanie dodatkowej pompy w grupie.

Komponent udostępnia w Home Assistant podstawowy podgląd pracy falownika/pompy IBO IVR-10 oraz zgodnych wariantów OEM używających tego samego protokołu grupowego.

To jest komponent do monitoringu. Nie służy do pełnego sterowania falownikiem.

## Hardware

Do połączenia z falownikiem potrzebny jest transceiver RS485 podłączony do UART w ESP. Linie RS485 falownika należy podłączyć do strony RS485 transceivera, a stronę TTL/UART transceivera do pinów TX/RX ESP.

Nie podłączaj magistrali RS485 falownika bezpośrednio do pinów UART ESP. RS485 używa innego poziomu i sposobu sygnalizacji niż UART TTL/CMOS i bez transceivera może dojść do uszkodzenia urządzeń.

Przykładowo, jeśli płytka ESP ma już wbudowany interfejs RS485, użyj jego pinów UART zgodnie z dokumentacją płytki.

## Wymagania

Falownik musi być skonfigurowany w trybie grupy zgodnym z komponentem:

- adres falownika głównego: `P022 = 1`,
- rotacja: `P023 = 0`,
- liczba pomp w grupie: `P024 = 2`,
- ESP działa jako druga pompa / urządzenie pomocnicze w grupie.

Jeżeli konfiguracja falownika jest inna, komponent może nie nawiązać poprawnej komunikacji.

## Konfiguracja ESPHome

Przykład konfiguracji:

```yaml
external_components:
  - source:
      type: git
      url: https://github.com/arturzx/esphome-ibo-ivr10.git
      ref: master
    components: [ibo_ivr10]

uart:
  - id: rs485_uart
    tx_pin: GPIO17
    rx_pin: GPIO18
    baud_rate: 9600
    stop_bits: 1
    data_bits: 8
    parity: NONE

ibo_ivr10:
  id: ivr10
  uart_id: rs485_uart

  connectivity:
    name: "Connectivity"

  pressure:
    name: "Pressure"

  pressure_setpoint:
    name: "Pressure Setpoint"

  pressure_deviation:
    name: "Pressure Deviation"

  running:
    name: "Running"

  saturated:
    name: "Saturated"

  regulator_output:
    name: "Regulator Output"

  frequency:
    name: "Frequency"

  state:
    name: "State"
```

## Encje w Home Assistant

### Connectivity

Informuje, czy falownik główny jest obecny na magistrali.

Stan `on` oznacza, że ESP widzi poprawną komunikację z falownika. Stan `off` oznacza brak komunikacji albo utratę kontaktu.

### Pressure

Aktualne ciśnienie raportowane przez falownik.

Jednostka: `bar`.

### Pressure Setpoint

Nastawa ciśnienia raportowana przez falownik.

Jednostka: `bar`.

To jest wartość tylko do odczytu. Zmiana nastawy powinna być wykonywana z panelu falownika.

### Pressure Deviation

Różnica między nastawą a aktualnym ciśnieniem:

```text
Pressure Deviation = Pressure Setpoint - Pressure
```

Wartość dodatnia oznacza, że ciśnienie jest poniżej nastawy. Wartość bliska zeru oznacza, że ciśnienie jest blisko zadanej wartości.

### Running

Informuje, że falownik jest w stanie pracy według komunikacji grupowej.

### Saturated

Informuje, że falownik zgłasza stan wysokiego zapotrzebowania / nasycenia układu. W praktyce oznacza to, że jedna pompa może nie wystarczać do utrzymania ciśnienia albo regulator pracuje w górnym zakresie.

### Regulator Output

Wartość wyjścia regulatora raportowana przez falownik.

Ta encja jest diagnostyczna. Może przekraczać typową maksymalną częstotliwość pracy, bo pokazuje zapotrzebowanie regulatora, a nie zawsze rzeczywistą częstotliwość napędu.

### Frequency

Częstotliwość pracy falownika.

Jednostka: `Hz`.

W normalnej pracy powinna odpowiadać częstotliwości widocznej na wyświetlaczu falownika.

### State

Stan pracy falownika:

- `idle` — falownik nie pracuje,
- `running` — falownik pracuje,
- `stopping` — falownik przechodzi z pracy do zatrzymania.

## Zachowanie po uruchomieniu ESP

Po starcie komponent nasłuchuje komunikacji z falownika. Jeżeli falownik jest już aktywny na magistrali, komponent dołącza do komunikacji i zaczyna publikować encje.

Jeżeli falownik jest w trybie samotnym i nie nadaje ramek grupowych, komponent może spróbować go wybudzić do trybu grupowego. Do tego używa ostatniej znanej nastawy `Pressure Setpoint`, zapisanej w pamięci ESP.

Jeżeli ESP nie zna jeszcze nastawy, nie wykona wybudzania, aby przypadkowo nie zmienić wartości widocznej na falowniku. W takiej sytuacji należy najpierw uruchomić falownik tak, aby komponent mógł odczytać aktualną nastawę.

## Ważne ograniczenia

Komponent nie odczytuje wszystkich parametrów falownika. Nie udostępnia między innymi:

- prądu silnika,
- napięcia wejściowego,
- temperatury,
- kodów błędów,
- pełnego statusu wewnętrznego falownika,
- informacji, czy przycisk `STOP` został użyty ręcznie.

Stan `idle` oznacza tylko, że falownik nie raportuje aktywnej pracy w komunikacji grupowej. Nie zawsze da się odróżnić zwykły postój od ręcznego zatrzymania przyciskiem `STOP`.

## Aktualizacja komponentu

Po podmianie plików komponentu w katalogu `components/ibo_ivr10` należy ponownie skompilować i wgrać konfigurację ESPHome.

W Home Assistant, po zmianie typu encji lub jej nazwy, czasem trzeba usunąć starą encję z rejestru encji albo odświeżyć integrację ESPHome.
