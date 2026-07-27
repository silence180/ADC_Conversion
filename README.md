# Zephyr ADC Acquisition — NUCLEO-G474RE

A reusable C++20 Zephyr RTOS application for single-channel ADC acquisition on
the ST NUCLEO-G474RE.

The application reads ADC1 channel 1 on PA0, averages multiple samples, converts
the raw ADC result to millivolts and reports measurements through Zephyr logging.

## Hardware

- ST NUCLEO-G474RE
- 10 kΩ potentiometer
- USB data cable
- Breadboard and jumper wires
- Digital multimeter

## Potentiometer Connections

| Potentiometer terminal | NUCLEO-G474RE |
|---|---|
| Outer terminal | 3V3 |
| Middle wiper | A0 / PA0 / ADC1_IN1 |
| Other outer terminal | GND |

Do not apply more than 3.3 V to PA0.

## Software

- Zephyr RTOS
- C++20
- West
- CMake
- Ninja
- Zephyr logging subsystem
- Zephyr ADC Devicetree API

## Features

- Devicetree-based ADC configuration
- ADC controller readiness validation
- Configurable sample averaging
- Integer-based raw ADC processing
- Raw-to-millivolt conversion
- Consecutive read-failure tracking
- No dynamic memory allocation
- Clear extension point for PWM and control logic

## Project Structure

```text
.
├── app.overlay
├── CMakeLists.txt
├── prj.conf
├── README.md
└── src
    └── main.cpp
# ADC_Conversion
