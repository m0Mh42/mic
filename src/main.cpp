#include <Arduino.h>
#include <EEPROM.h>
#include <math.h>
#include <ResponsiveAnalogRead.h>
#include <TM1638Anode.h>
#include <TM16xxDisplay.h>
#include <TM16xxButtons.h>

// Module connection pins (Digital Pins)
#define DIO 2 // 2
#define CLK 3 // 3
#define STB 5 // 4
#define ANALOG_INPUT A0
#define ANALOG_FILTER_INPUT A1

#define BLINK_TIME_MS 500
#define BUTTON_TIME_MS 100

#define FREQUENCY 16000000        // Hz
#define DISPLAY_REFRESH_WAIT 2500 // us

#define ENTER 0b00000001
#define BACK 0b00000010
#define UP 0b00000100
#define DOWN 0b00001000

#define R1 2200
#define R2 1000

#define CODE_NUMBER 1000

// float R1 = 9660, R2 = 969; // 9790 971

typedef enum Modes
{
  DISPLAY_MODE,
  MENU_MODE,
  EDIT_MODE
} Modes;

typedef enum Items
{
  SCALE_ITEM,
  LOCK_ITEM,
  RANGE_ITEM,
  OFFSET_ITEM,
  CALIBRATION_ITEM,
  BACK_ITEM
} Items;

const uint8_t item_count = 6;

uint8_t mode = DISPLAY_MODE, menu_item = SCALE_ITEM, cursor_pos = 0;

uint16_t output_scale = 1000;
uint16_t code_number = 0;
uint8_t input_range = 10;
// uint16_t set_value = 1000;
float voltage_offset = 0;
float calibration_coefficient = 1;
int16_t menu_temp_item = 0;

unsigned long time_enter = 0;
unsigned long blink_time = 0;
unsigned long button_time = 0;
bool blink = false;
bool enter_pressed = false;

uint8_t button_laststate = 0;

int analog_read[100];
int analog_noise[100];
float input_temp, input_temp_last, noise_temp, input_volt;
// float voltage_coefficient = 5 / 1024.0 / (float)(R2 / (float)(R1 + R2));
#define VOLTAGE_COEFFICIENT 0.0157671004

char up_display_buffer[9] = "        ", down_display_buffer[9] = "        ", display_buffer[17] = "                ";

bool high_freq = false;
bool process_button = false;

ResponsiveAnalogRead analogInput(ANALOG_INPUT, true);
ResponsiveAnalogRead filterInput(ANALOG_FILTER_INPUT, true);

TM1638Anode display_anode(STB, CLK, DIO, false);
TM16xxDisplay display(&display_anode, 9);
TM16xxButtons buttons(&display_anode);

float mapfloat(float x, long in_min, long in_max, long out_min, long out_max)
{
  return (float)(x - in_min) * (float)(out_max - out_min) / (float)((float)(in_max - in_min) + out_min);
}

void SaveArguments()
{
  EEPROM.write(0x10, 0x42);
  EEPROM.write(0x20, input_range);
  EEPROM.write(0x21, (uint8_t)(output_scale >> 8));
  EEPROM.write(0x22, (uint8_t)(output_scale & 0xFF));
  EEPROM.write(0x23, (uint8_t)(voltage_offset * 100));
  EEPROM.put(0x24, calibration_coefficient);
}

void LoadArguments()
{
  uint8_t flag = EEPROM.read(0x10);
  if (flag != 0x42)
  {
    SaveArguments();
    return;
  }
  input_range = EEPROM.read(0x20);
  output_scale = EEPROM.read(0x21) << 8 | EEPROM.read(0x22);
  voltage_offset = EEPROM.read(0x23) / 100.0;
  EEPROM.get(0x24, calibration_coefficient);
  // uint32_t calibration_coefficient_byte = EEPROM.read(0x24) << 24 | EEPROM.read(0x25) << 16 | EEPROM.read(0x26) << 8 | EEPROM.read(0x27);
  // calibration_coefficient = *(float *)&calibration_coefficient_byte;
}

void SerialPrintBinary(byte inByte)
{
  for (int b = 7; b >= 0; b--)
  {
    Serial.print(bitRead(inByte, b));
  }
  Serial.print("\n");
}

void SendString(const char *up_string, const char *down_string)
{
  strncpy(display_buffer, up_string, 8);
  strncpy(display_buffer + 8, down_string, 8);
  display.println(display_buffer);
  strncpy(up_display_buffer, up_string, 8);
  strncpy(down_display_buffer, down_string, 8);
}

void RefreshDisplay()
{
  display.println(display_buffer);
}

void SendStringUp(const char *up_string)
{
  strncpy(display_buffer, up_string, 8);
  display.println(display_buffer);
  strncpy(up_display_buffer, up_string, 8);
}

void SendStringDown(const char *down_string)
{
  strncpy(display_buffer, down_string, 8);
  display.println(display_buffer);
  strncpy(down_display_buffer, down_string, 8);
}

void SendFloatUp(float val)
{
  char val_string[9];
  dtostrf(val, 5, 1, val_string);
  SendStringUp(val_string);
}

void SendFloatDown(float val)
{
  char val_string[9];
  dtostrf(val, 5, 1, val_string);
  SendStringDown(val_string);
}

void SendFloatDownPrecision(float val)
{
  char val_string[9];
  dtostrf(val, 5, 3, val_string);
  SendStringDown(val_string);
}

void SendFloats(float up, float down)
{
  SendFloatUp(up);
  SendFloatDown(down);
}

void SendNumberUp(int16_t val)
{
  char val_buff[9];
  val_buff[8] = 0;
  itoa(val, val_buff, 10);
  strncpy(up_display_buffer, val_buff, 8);
  strncpy(display_buffer, up_display_buffer, 8);
  display.println(display_buffer);
}
void SendNumberDown(int16_t val)
{
  char val_buff[9];
  val_buff[8] = 0;
  itoa(val, val_buff, 10);
  strncpy(down_display_buffer, val_buff, 8);
  strncpy(display_buffer + 8, down_display_buffer, 8);
  display.println(display_buffer);
}

void UpdateNumberDownBuffer(int16_t val)
{
  char val_buff[9];
  val_buff[8] = 0;
  itoa(val, val_buff, 10);
  strncpy(down_display_buffer, val_buff, 8);
  strncpy(display_buffer + 8, down_display_buffer, 8);
}

void SendNumbers(uint16_t up, uint16_t down)
{
  SendNumberUp(up);
  SendNumberDown(down);
}

void UpdateSegmentUp(size_t index, char value)
{
  // display.display7Seg(index, value);
  display_anode.setSegments(0b00000001 << index, value);
}

void UpdateSegmentDown(size_t index, char value)
{
  display_anode.setSegments(0b00010000 << index, value);
  // display.display7Seg(index + 4, value);
}

uint8_t ReadButtons()
{
  uint8_t buttons_value = 0;
  buttons_value = buttons.readButtons();
  return buttons_value;
}

void updateDisplay()
{
  UpdateNumberDownBuffer(menu_temp_item);
  RefreshDisplay();
  blink_time = millis();
  blink = false;
}

int32_t TenthPow(uint8_t power)
{
  uint32_t val = 1;
  for (size_t i = 0; i < power; i++)
  {
    val *= 10;
  }
  return val;
}

void updateMenuTempItem(int direction)
{
  int16_t size = direction * TenthPow(cursor_pos);
  if ((menu_temp_item < 0 || menu_temp_item > 9999) && (menu_item % item_count != OFFSET_ITEM))
    menu_temp_item = 0;
  if ((menu_temp_item < -100 || menu_temp_item > 100) && (menu_item % item_count == OFFSET_ITEM))
    menu_temp_item = 0;
  if ((menu_temp_item + size < 0 || menu_temp_item + size > 9999) && (menu_item % item_count != OFFSET_ITEM))
    return;
  if ((menu_temp_item + size < -100 || menu_temp_item + size > 100) && (menu_item % item_count == OFFSET_ITEM))
    return;
  menu_temp_item += size;
  updateDisplay();
}

void enterEditMode()
{
  switch (menu_item % item_count)
  {
  case SCALE_ITEM:
    menu_temp_item = output_scale;
    break;
  case LOCK_ITEM:
    menu_temp_item = code_number;
    break;
  case RANGE_ITEM:
    menu_temp_item = input_range;
    break;
  case OFFSET_ITEM:
    menu_temp_item = voltage_offset * 100;
    break;
  case CALIBRATION_ITEM:
    menu_temp_item = calibration_coefficient * 1000.0;
    break;
  case BACK_ITEM:
    code_number = 0;
    mode = DISPLAY_MODE;
    return;
  }
  mode = EDIT_MODE;
  cursor_pos = 0;
  updateMenuTempItem(0);
}

void saveEditMode()
{
  switch (menu_item % item_count)
  {
  case SCALE_ITEM:
    output_scale = menu_temp_item;
    break;
  case LOCK_ITEM:
    code_number = menu_temp_item;
    break;
  case RANGE_ITEM:
    input_range = menu_temp_item;
    break;
  case OFFSET_ITEM:
    voltage_offset = menu_temp_item / 100.0;
    break;
  case CALIBRATION_ITEM:
    calibration_coefficient = menu_temp_item / 1000.0;
    break;
  }
  mode = MENU_MODE;
  SaveArguments();
}

void updateEditMode()
{
  if (menu_item % item_count != OFFSET_ITEM)
  {
    if (cursor_pos < 3)
    {
      cursor_pos++;
    }
    else
    {
      saveEditMode();
    }
  }
  else
  {
    if (cursor_pos < 2)
    {
      cursor_pos++;
    }
    else
    {
      saveEditMode();
    }
  }
}

void handleBackButton()
{
  if (mode == EDIT_MODE)
  {
    if (cursor_pos > 0)
    {
      cursor_pos--;
    }
    else
    {
      mode = MENU_MODE;
    }
  }
  else if (mode == MENU_MODE)
  {
    code_number = 0;
    mode = DISPLAY_MODE;
  }
}

void handleDownButton()
{
  if (mode == MENU_MODE && button_laststate != DOWN)
  {
    menu_item++;
    if (menu_item > item_count - 1 && code_number == CODE_NUMBER)
      menu_item = 0;
    else if (menu_item > 1 && code_number != CODE_NUMBER)
      menu_item = 0;
  }
  else if (mode == EDIT_MODE)
  {
    updateMenuTempItem(-1);
  }
}

void handleUpButton()
{
  if (mode == MENU_MODE && button_laststate != UP)
  {
    menu_item--;
    if (menu_item > item_count - 1 && code_number == 420)
      menu_item = item_count - 1;
    else if (menu_item > 1 && code_number != 420)
      menu_item = 1;
  }
  else if (mode == EDIT_MODE)
  {
    updateMenuTempItem(1);
  }
}

void handleEnterButton()
{
  if (mode == DISPLAY_MODE)
  {
    if (enter_pressed == false)
    {
      enter_pressed = true;
      time_enter = millis();
    }
    if (enter_pressed == true && millis() - time_enter > 3000)
    {
      mode = MENU_MODE;
      enter_pressed = false;
    }
  }
  else if (mode == MENU_MODE && ENTER != button_laststate)
  {
    enterEditMode();
  }
  else if (mode == EDIT_MODE && ENTER != button_laststate)
  {
    updateEditMode();
  }
}

void handleButtonPress(uint8_t buttons)
{
  // Serial.println(millis() - button_time);
  if (millis() - button_time > BUTTON_TIME_MS)
  {
    if (buttons == ENTER)
    {
      // Serial.println("button pressed");
      handleEnterButton();
    }
    else if (buttons == BACK && BACK != button_laststate)
    {
      handleBackButton();
    }
    else if (buttons == DOWN)
    {
      handleDownButton();
    }
    else if (buttons == UP)
    {
      handleUpButton();
    }
    if ((buttons & ENTER) != ENTER)
    {
      enter_pressed = false;
    }
    if (buttons != 0)
      button_time = millis();
    button_laststate = buttons;
  }
}

void handleEditModeDisplay()
{
  if (millis() - blink_time > BLINK_TIME_MS)
  {
    if (blink == false)
    {
      UpdateNumberDownBuffer(menu_temp_item);
      UpdateSegmentDown(3 - cursor_pos, '_');
      blink_time = millis();
      blink = true;
    }
    else
    {
      UpdateNumberDownBuffer(menu_temp_item);
      blink_time = millis();
      blink = false;
    }
  }
  RefreshDisplay();
}

void handleMenuDisplay()
{
  switch (menu_item % item_count)
  {
  case SCALE_ITEM:
    SendStringUp("o.scl");
    SendFloatDownPrecision(abs(output_scale));
    break;
  case LOCK_ITEM:
    SendStringUp("code");
    SendFloatDownPrecision(code_number);
    break;
  case RANGE_ITEM:
    SendStringUp("i.rng");
    SendFloatDownPrecision(input_range);
    break;
  case OFFSET_ITEM:
    SendStringUp("i.off");
    SendFloatDownPrecision(voltage_offset);
    break;
  case CALIBRATION_ITEM:
    SendStringUp("cal");
    SendFloatDownPrecision(calibration_coefficient);
    break;
  case BACK_ITEM:
    SendStringUp("back");
    SendFloatDownPrecision(0.0);
  }
}

void handleMainDisplay()
{
  input_temp = analogInput.getValue();
  input_volt = mapfloat(input_temp * VOLTAGE_COEFFICIENT * calibration_coefficient + voltage_offset, 0, input_range, 0, output_scale); // 5 / 1024.0 / (float)(R2 / (float)(R1 + R2))
  SendFloats(input_volt, output_scale);
}

void setup()
{
  Serial.begin(9600);
  // SaveArguments();
  LoadArguments();
  analogReference(DEFAULT);
  // SaveArguments();
  display.setIntensity(7);
  display.println("8.8.8.8.8.8.8.8.8.");
  delay(2500);
  display.println("         ");
  SendString("hi", "m042");
  while (1)
  {
    /* code */
  }
}
void loop()
{
  analogInput.update();
  filterInput.update();

  // Input reading and processing
  // Main Display
  if (mode == DISPLAY_MODE)
  {
    handleMainDisplay();
  }

  // Display the current mode and values
  if (mode == MENU_MODE)
  {
    handleMenuDisplay();
    if (millis() - button_time > 10000)
      mode = DISPLAY_MODE;
  }

  // Edit Mode Display
  if (mode == EDIT_MODE)
  {
    handleEditModeDisplay();
    if (millis() - button_time > 10000)
      mode = DISPLAY_MODE;
  }

  // Process Buttons
  uint8_t buttons = ReadButtons();
  Serial.println(buttons);
  // Serial.println(buttons);
  handleButtonPress(buttons);
}