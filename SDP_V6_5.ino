/* SDP V6.5 - Arduino Mega 2560
   Automatic solar-based power mode; D37 switch no longer used.
   V5.5 state functions; measured data center DC bus power.
   Active-HIGH coils: PEM NO; all other contacts NC.
   Use independent battery protection, DC-rated relays and uninterrupted controller power.
   NC contacts reclose on reset/power loss; software cannot guarantee isolation.
   Enable overlap only with verified reverse-current isolation on both sources.
   Enable batteryless mode only if MPPT supports it and live battery switching.
*/

#include <Wire.h>
#include "INA226.h"
#include <LiquidCrystal_I2C.h>
#include <math.h>

// Devices and pins
LiquidCrystal_I2C lcd(0x27, 16, 2);
INA226 INA(0x40); // DC bus current; independent PEM VBUS sensing if supported
INA226 INA_Solar(0x41); // PV input to MPPT
const int PEM_relay = 25; // NO: HIGH closes
const int Solar_Battery_relay = 27; // NC: LOW closes
const int Fan_relay = 29;
const int Comm_relay = 31;
const int IT_relay = 33;
const int Battery_disconnect_relay = 35; // NC: LOW connects battery to MPPT

// Change only after manufacturer confirms batteryless and live switching support.
const bool MPPT_BATTERYLESS_CONFIRMED = false;
// Enable only after verifying both sources can overlap safely (DC OR-ing).
const bool SOURCE_OVERLAP_CONFIRMED = false;
const int Battery_Voltage_Pin = A3; // Scaled terminal voltage; never connect raw battery voltage.
const int Data_Center_Voltage_Pin = A1;
const int PEM_Voltage_Pin = A2; // Optional separate scaled PEM voltage sensor.
// true only if INA226 VBUS senses PEM independently of the bus shunt.
const bool PEM_VOLTAGE_FROM_INA = true;
const float PEM_ADC_FULL_SCALE = 36.0; // Calibrate if using the A2 alternative.

// Power and voltage thresholds (W, V).
const float Solar_day_threshold = 25.0;
const float Solar_low_day_threshold = 15.0;
const float Solar_night_threshold = 3.0;
const float PEM_cutoff = 24.0; // Request battery backup below this voltage.
// Warning only: no software PEM undervoltage shutdown.
const float PEM_warning_voltage = 22.0;
const float Solar_shunt = 0.002;
const float Solar_max_current = 20.0; // Verify module current rating

// 12 V LiFePO4: provisional voltage thresholds, not an exact SOC measurement.
const float Battery_ADC_FULL_SCALE = 23.2993; // Calibrated: 14.7 V indicated, 13.7 V measured.
const float Battery_cutoff = 12.9;
const float Battery_recovery = 13.2;
// Provisional lower bound for a brief startup overlap; verify against battery/BMS limits.
const float STARTUP_OVERLAP_MIN_BATTERY_V = 12.5;
const float Data_Center_shunt = 0.002; // R002; verify the actual shunt.
const float Data_Center_max_current = 20.0; // Verify module and wiring rating.
const float Data_Center_ADC_FULL_SCALE = 25.0; // Calibrate A1; ensure adequate voltage range.

// Timing constants in milliseconds. Verify transfer/settling times on hardware.
const unsigned long PEM_fault_time = 2000UL;
const unsigned long STARTUP_SETTLE_MS = 5000UL; // Allow MPPT and solar readings to settle.
const unsigned long SAMPLE_MS = 100UL;
const unsigned long DISPLAY_MS = 1000UL;
const unsigned long MODE_SETTLE_MS = 500UL;
const unsigned long SOLAR_BAND_STABLE_MS = 2000UL;
const unsigned long SOLAR_LOAD_SETTLE_MS = 500UL;
const unsigned long TRANSFER_DEAD_MS = 100UL; // Fallback without source isolation
const unsigned long TRANSFER_OVERLAP_MS = 500UL;
const unsigned long BATTERY_BACKUP_SETTLE_MS = 2000UL;
const unsigned long BATTERY_RECOVERY_MS = 60000UL;

// Operating states and commanded source (SourceOff is a protection interlock).
enum OperatingState { DAYTIME, CLOUDY, NIGHTTIME, PEM_FAULT };
enum Source { SourceOff, SourceSolarBattery, SourcePEM };
enum SolarBand { SolarNight, SolarCloudy, SolarLowDay, SolarNormalDay };

OperatingState Relay_state = NIGHTTIME;
Source activeSource = SourceSolarBattery;
Source transferTarget = SourceOff; // Incoming source during overlap
unsigned long transferSince = 0;

// Measurements and control flags
float Solar_voltage = 0.0, Solar_current = 0.0, Solar_power = 0.0;
float PEM_Voltage = 0.0;
float Data_Center_Voltage = 0.0, Data_Center_Current = 0.0, Data_Center_Power = 0.0;
bool dataCenterValid = false;
bool solarReady = false, pemReady = false;
bool solarValid = false, pemValid = false;
float Battery_Voltage = 0.0;
bool batteryValid = false, dischargeOK = false;
bool batteryLowLatched = false;
bool batteryRecoveryTiming = false;
unsigned long batteryRecoverySince = 0;
unsigned long lastBatteryRecoverySample = 0;
bool pemLowTiming = false, pemFaultLatched = false;
unsigned long pemLowSince = 0, allOffSince = 0;
unsigned long lastSample = 0, lastDisplay = 0;
bool lowPowerMode = false;
bool batteryDisconnected = false;
SolarBand solarBand = SolarNight;
SolarBand pendingSolarBand = SolarNight;
bool solarBandInitialized = false;
unsigned long solarBandSince = 0;
bool restoreITPending = false;
bool batteryChanging = false;
bool pendingBatteryDisconnect = false;
bool batteryCommanded = false;
unsigned long batteryChangeSince = 0;
unsigned long solarConnectedSince = 0;
unsigned long startupSince = 0;
bool startupComplete = false;
bool startupBatteryTransfer = false;

// Function declarations
void Start_up();
void Startup_Wait(unsigned long now);
bool Startup_Battery_Transfer(unsigned long now);
void State_Daytime(unsigned long now);
void State_Cloudy(unsigned long now);
void State_nighttime(unsigned long now);
void PEM_Down(unsigned long now);
void Battery_Down(unsigned long now);
void State_Shutdown(unsigned long now);
void updateSolarMode(unsigned long now);
void updateState(unsigned long now);
void checkPEMFault(unsigned long now);
void setLoads(bool enable);
void openSources(unsigned long now);
void setSourceRelay(Source source, bool closed);
void selectSource(Source requested, unsigned long now);
bool batteryDisconnectRequested();
bool serviceBatteryConnection(unsigned long now);
bool mpptAllowed();
void updateBatteryRecovery(unsigned long now);
void protectBatteryOutput(unsigned long now);
bool readRegister(uint8_t addr, uint8_t reg, uint16_t &value);
bool Solar_Power_Read();
bool PEM_Volt_read();
void Battery_Volt_read(unsigned long now);
bool Data_Center_Load_Read();
void DATA_CENTER_LOAD_WATT();
const char* lcdState();
const char* stateName();
const char* sourceName();
void printMeasurements();

void setup()
{
  Start_up();
  pinMode(Battery_Voltage_Pin, INPUT);
  pinMode(Data_Center_Voltage_Pin, INPUT);
  if (!PEM_VOLTAGE_FROM_INA) pinMode(PEM_Voltage_Pin, INPUT);

  Serial.begin(115200);
  Wire.begin();
  Wire.setWireTimeout(25000, true); // Prevent an I2C hang from blocking control.

  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Initializing...");

  pemReady = INA.begin();
  if (pemReady) pemReady = INA.setAverage(INA226_16_SAMPLES);
  if (pemReady) pemReady = INA.setModeShuntBusContinuous();

  solarReady = INA_Solar.begin();
  if (solarReady) solarReady = INA_Solar.setMaxCurrentShunt(Solar_max_current, Solar_shunt, false) == 0;
  if (solarReady) solarReady = INA_Solar.setAverage(INA226_16_SAMPLES);
  if (solarReady) solarReady = INA_Solar.setModeShuntBusContinuous();

  if (PEM_VOLTAGE_FROM_INA)
    Serial.println("PEM VBUS must sense PEM independently of DC bus shunt.");
  else
    Serial.println("PEM voltage measured at A2.");

  if (pemReady == false)
  {
    Serial.println("INA226 0x40 initialization failed.");
  }
  if (solarReady == false)
  {
    Serial.println("Solar INA226 initialization failed.");
  }
  if (Battery_cutoff <= 0.0 || Battery_recovery <= Battery_cutoff ||
    Battery_ADC_FULL_SCALE <= Battery_recovery)
  {
    Serial.println("Battery voltage settings invalid.");
  }

  Serial.println("PEM below 22 V: warning only; verify equipment hardware protection.");

  if (!SOURCE_OVERLAP_CONFIRMED)
  {
    Serial.println("Source overlap not verified: break-before-make active.");
  }

  startupSince = millis();
  lastSample = startupSince;
  solarConnectedSince = startupSince;
}

void loop()
{
  unsigned long now = millis();

  if (now - lastSample < SAMPLE_MS) return;
  if (now - lastSample > 2 * SAMPLE_MS)
  {
    pemLowTiming = false;
    pendingSolarBand = solarBand;
    solarBandSince = now;
  }
  lastSample = now;

  Battery_Volt_read(now);
  // Invalid readings and deeper undervoltage must not wait for an overlap.
  if (startupComplete || !batteryValid || Battery_Voltage < STARTUP_OVERLAP_MIN_BATTERY_V)
  {
    startupBatteryTransfer = false;
    protectBatteryOutput(now);
  }
  solarValid = Solar_Power_Read();
  pemValid = PEM_Volt_read();
  now = millis();
  Battery_Volt_read(now);
  if (!Startup_Battery_Transfer(now)) protectBatteryOutput(now);

  // Finish any early transfer before beginning automatic state selection.
  if (!startupComplete && !startupBatteryTransfer && now - startupSince >= STARTUP_SETTLE_MS)
  {
    startupComplete = true;
  }

  if (!startupComplete)
  {
    Startup_Wait(now);
  }
  else
  {
    bool solarSettling = lowPowerMode && batteryDisconnected && solarValid &&
      activeSource == SourceSolarBattery && now - solarConnectedSince < SOLAR_LOAD_SETTLE_MS;

    if (!batteryChanging && !solarSettling)
    {
      updateSolarMode(now);
      updateState(now);
    }
    if (batteryChanging || solarSettling)
    {
      pendingSolarBand = solarBand;
      solarBandSince = now;
    }

    bool batteryReady = serviceBatteryConnection(now);
    if (batteryReady)
    {
      switch (Relay_state)
      {
        case DAYTIME:   State_Daytime(now); break;
        case CLOUDY:    State_Cloudy(now); break;
        case NIGHTTIME: State_nighttime(now); break;
        case PEM_FAULT: PEM_Down(now); break;
      }
    }
    if (batteryReady || SOURCE_OVERLAP_CONFIRMED) setLoads(activeSource != SourceOff);
  }

  if (now - lastDisplay >= DISPLAY_MS)
  {
    lastDisplay = now;
    DATA_CENTER_LOAD_WATT();
  }
}

void Start_up()
{
  // All relay coils OFF: NC contacts closed, PEM NO contact open.
  digitalWrite(PEM_relay, LOW);
  digitalWrite(Solar_Battery_relay, LOW);
  digitalWrite(Fan_relay, LOW);
  digitalWrite(Comm_relay, LOW);
  digitalWrite(IT_relay, LOW);
  digitalWrite(Battery_disconnect_relay, LOW);

  pinMode(PEM_relay, OUTPUT);
  pinMode(Solar_Battery_relay, OUTPUT);
  pinMode(Fan_relay, OUTPUT);
  pinMode(Comm_relay, OUTPUT);
  pinMode(IT_relay, OUTPUT);
  pinMode(Battery_disconnect_relay, OUTPUT);
  activeSource = SourceSolarBattery;
}

// Hold solar/battery power during startup, unless battery protection trips.
void Startup_Wait(unsigned long now)
{
  if (startupBatteryTransfer || (dischargeOK && activeSource == SourceSolarBattery))
  {
    setLoads(true);
    return;
  }

  // Use PEM if available; normal state selection still waits five seconds.
  State_nighttime(now);
  setLoads(activeSource != SourceOff);
}

// Early cloudy/nighttime transfer at the battery cutoff during startup.
bool Startup_Battery_Transfer(unsigned long now)
{
  bool eligible = !startupComplete && SOURCE_OVERLAP_CONFIRMED &&
    activeSource == SourceSolarBattery && !dischargeOK && !batteryDisconnected &&
    batteryValid && Battery_Voltage >= STARTUP_OVERLAP_MIN_BATTERY_V &&
    pemValid && PEM_Voltage >= PEM_cutoff;

  bool cloudyOrNight = solarValid && Solar_power < Solar_low_day_threshold;
  bool newTransfer = cloudyOrNight && Battery_Voltage <= Battery_cutoff &&
    transferTarget == SourceOff;

  if (!eligible || (!startupBatteryTransfer && !newTransfer))
  {
    startupBatteryTransfer = false;
    return false;
  }

  // The normal transfer routine closes PEM, waits 500 ms, then opens MPPT.
  // Battery remains connected for charging; no new MPPT discharge is permitted.
  selectSource(SourcePEM, now);
  startupBatteryTransfer = transferTarget == SourcePEM;
  return true;
}

// Daytime: use MPPT only when the load path is permitted.
void State_Daytime(unsigned long now)
{
  if (solarValid && mpptAllowed())
  {
    selectSource(SourceSolarBattery, now);
    return;
  }
  State_nighttime(now); // MPPT unavailable: use PEM if its reading is valid.
}

// Cloudy and nighttime: PEM supplies the loads; battery may recharge.
void State_Cloudy(unsigned long now)
{
  State_nighttime(now);
}

void State_nighttime(unsigned long now)
{
  if (pemValid)
  {
    selectSource(SourcePEM, now);
    return;
  }
  State_Shutdown(now);
}

// PEM fault: try battery backup first, in either power mode.
void PEM_Down(unsigned long now)
{
  if (mpptAllowed())
  {
    selectSource(SourceSolarBattery, now);
    return;
  }
  Battery_Down(now);
}

// Battery unavailable: keep PEM connected if its voltage measurement is valid.
void Battery_Down(unsigned long now)
{
  if (pemValid)
  {
    selectSource(SourcePEM, now);
    return;
  }
  State_Shutdown(now);
}

// No permitted source: disconnect loads and both source outputs.
void State_Shutdown(unsigned long now)
{
  selectSource(SourceOff, now);
}

// Select the power mode automatically using measured PV power.
void updateSolarMode(unsigned long now)
{
  if (!solarValid)
  {
    solarBand = SolarNight;
    pendingSolarBand = SolarNight;
    solarBandSince = now;
    // Keep the existing IT mode on invalid measurements; use PEM instead of PV.
    return;
  }

  SolarBand measuredBand = SolarNight;
  if (Solar_power >= Solar_night_threshold) measuredBand = SolarCloudy;
  if (Solar_power >= Solar_low_day_threshold) measuredBand = SolarLowDay;
  if (Solar_power > Solar_day_threshold) measuredBand = SolarNormalDay;

  // First valid classification after startup is immediate.
  bool firstClassification = !solarBandInitialized;
  if (firstClassification)
  {
    solarBandInitialized = true;
    solarBand = measuredBand;
    pendingSolarBand = measuredBand;
    solarBandSince = now;
  }

  if (measuredBand != pendingSolarBand)
  {
    pendingSolarBand = measuredBand;
    solarBandSince = now;
  }

  if (!firstClassification && now - solarBandSince < SOLAR_BAND_STABLE_MS) return;
  solarBand = pendingSolarBand;

  bool selectedLow = solarBand == SolarLowDay;
  if (selectedLow == lowPowerMode) return;

  lowPowerMode = selectedLow;
  restoreITPending = !lowPowerMode;
  if (lowPowerMode) digitalWrite(IT_relay, HIGH);
}

// Operating state and PEM fault detection
void updateState(unsigned long now)
{
  bool daytimePower = solarBand == SolarNormalDay ||
    (solarBand == SolarLowDay && MPPT_BATTERYLESS_CONFIRMED);

  if (solarValid && daytimePower)
  {
    Relay_state = DAYTIME;
    pemLowTiming = false;
    pemFaultLatched = false;
    return;
  }

  Relay_state = NIGHTTIME;
  if (solarValid && solarBand != SolarNight) Relay_state = CLOUDY;

  checkPEMFault(now);
  if (pemFaultLatched) Relay_state = PEM_FAULT;
}

void checkPEMFault(unsigned long now)
{
  // Clear the PEM fault immediately at 24 V.
  if (pemValid && PEM_Voltage >= PEM_cutoff)
  {
    pemFaultLatched = false;
    pemLowTiming = false;
    return;
  }

  if (pemFaultLatched) return;

  if (activeSource != SourcePEM || !pemValid || PEM_Voltage >= PEM_cutoff)
  {
    pemLowTiming = false;
    return;
  }

  if (!pemLowTiming)
  {
    if (!batteryDisconnected) digitalWrite(Battery_disconnect_relay, LOW);
    pemLowTiming = true;
    pemLowSince = now;
    return;
  }

  if (now - pemLowSince < PEM_fault_time) return;
  pemFaultLatched = true;
  pemLowTiming = false;
}

// Relay control and timed source transfers

void setLoads(bool enable)
{
  // Load contacts are normally closed: LOW = ON, HIGH = OFF.
  digitalWrite(Fan_relay, enable ? LOW : HIGH);
  digitalWrite(Comm_relay, enable ? LOW : HIGH);
  // After low power, restore IT only after the requested source is selected.
  if (restoreITPending && enable && !batteryChanging && transferTarget == SourceOff)
  {
    Source desired = SourcePEM;
    if ((Relay_state == DAYTIME || Relay_state == PEM_FAULT) && mpptAllowed())
      desired = SourceSolarBattery;
    if (activeSource == desired) restoreITPending = false;
  }
  digitalWrite(IT_relay,
    (enable && !lowPowerMode && !batteryChanging && !restoreITPending) ? LOW : HIGH);
}

void openSources(unsigned long now)
{
  digitalWrite(PEM_relay, LOW);
  digitalWrite(Solar_Battery_relay, HIGH);

  activeSource = SourceOff;
  transferTarget = SourceOff;
  allOffSince = now;
  pemLowTiming = false;
}

void setSourceRelay(Source source, bool closed)
{
  switch (source)
  {
    case SourcePEM: digitalWrite(PEM_relay, closed ? HIGH : LOW); break;
    case SourceSolarBattery: digitalWrite(Solar_Battery_relay, closed ? LOW : HIGH); break;
    case SourceOff: break;
  }
}

void selectSource(Source requested, unsigned long now)
{
  if (requested == SourceOff)
  {
    if (activeSource != SourceOff || transferTarget != SourceOff)
    {
      setLoads(false);
      openSources(now);
    }
    return;
  }

  if (requested == SourceSolarBattery && requested != activeSource && !mpptAllowed())
  {
    if (transferTarget == SourceSolarBattery)
    {
      setSourceRelay(transferTarget, false);
      transferTarget = SourceOff;
    }
    return;
  }

  if (transferTarget != SourceOff)
  {
    // If the request changes, cancel the incoming contact, not the old source.
    if (requested != transferTarget)
    {
      setSourceRelay(transferTarget, false);
      transferTarget = SourceOff;
      return;
    }

    if (now - transferSince < TRANSFER_OVERLAP_MS) return;

    setSourceRelay(activeSource, false);
    activeSource = transferTarget;
    transferTarget = SourceOff;
    if (activeSource == SourceSolarBattery) solarConnectedSince = now;
    pemLowTiming = false;
    return;
  }

  if (requested == activeSource) return;

  if (activeSource == SourceOff)
  {
    if (!SOURCE_OVERLAP_CONFIRMED && now - allOffSince < TRANSFER_DEAD_MS) return;
    setSourceRelay(requested, true);
    activeSource = requested;
    if (requested == SourceSolarBattery) solarConnectedSince = now;
    pemLowTiming = false;
    return;
  }

  if (SOURCE_OVERLAP_CONFIRMED)
  {
    setSourceRelay(requested, true);
    transferTarget = requested;
    transferSince = now;
    return;
  }

  // Break-before-make if overlap has not been verified.
  setLoads(false);
  openSources(now);
}

// Battery connection and protection

bool batteryDisconnectRequested()
{
  return MPPT_BATTERYLESS_CONFIRMED && lowPowerMode &&
    Relay_state == DAYTIME && solarValid;
}

bool serviceBatteryConnection(unsigned long now)
{
  bool wantOpen = batteryDisconnectRequested();

  if (!batteryChanging)
  {
    if (wantOpen == batteryDisconnected) return true;

    batteryChanging = true;
    pendingBatteryDisconnect = wantOpen;
    batteryCommanded = false;
    batteryChangeSince = now;

    if (!SOURCE_OVERLAP_CONFIRMED)
    {
      setLoads(false);
      openSources(now);
    }
  }

  if (!batteryCommanded)
  {
    if (wantOpen != pendingBatteryDisconnect)
    {
      if (transferTarget != SourceOff) selectSource(activeSource, now);
      batteryChanging = false;
      return false;
    }

    if (SOURCE_OVERLAP_CONFIRMED)
    {
      // Do not disconnect an MPPT that is still supplying the bus.
      if (activeSource == SourceSolarBattery || transferTarget != SourceOff)
      {
        if (!pemValid || PEM_Voltage < PEM_cutoff)
        {
          // Cancel an unfinished overlap and keep the original source.
          if (transferTarget != SourceOff)
          {
            selectSource(activeSource, now);
          }
          batteryChanging = false; // Re-evaluate the state at the next sample.
          return false;
        }
        selectSource(SourcePEM, now);
        if (activeSource != SourcePEM || transferTarget != SourceOff) return false;
      }
    }
    else if (now - batteryChangeSince < TRANSFER_DEAD_MS)
    {
      return false;
    }

    batteryDisconnected = pendingBatteryDisconnect;
    digitalWrite(Battery_disconnect_relay, batteryDisconnected ? HIGH : LOW);
    batteryCommanded = true;
    batteryChangeSince = now;
    return false;
  }

  // If a fault requires an actual battery reconnection, allow 2 s to settle.
  unsigned long settleTime = MODE_SETTLE_MS;
  if (!batteryDisconnected && Relay_state == PEM_FAULT)
    settleTime = BATTERY_BACKUP_SETTLE_MS;
  if (now - batteryChangeSince < settleTime) return false;

  batteryChanging = false;
  return wantOpen == batteryDisconnected;
}

bool mpptAllowed()
{
  if (batteryChanging) return false;
  if (lowPowerMode && Relay_state != PEM_FAULT)
    return MPPT_BATTERYLESS_CONFIRMED && batteryDisconnected;

  return !batteryDisconnected && dischargeOK;
}

void updateBatteryRecovery(unsigned long now)
{
  if (!batteryValid || Battery_Voltage <= Battery_cutoff)
  {
    batteryLowLatched = true;
    batteryRecoveryTiming = false;
    return;
  }

  bool recovering = batteryLowLatched && Battery_Voltage >= Battery_recovery &&
    !batteryDisconnected && !batteryChanging &&
    activeSource != SourceSolarBattery && transferTarget != SourceSolarBattery;

  if (!recovering)
  {
    batteryRecoveryTiming = false;
    return;
  }

  if (!batteryRecoveryTiming || now - lastBatteryRecoverySample > 2 * SAMPLE_MS)
  {
    batteryRecoveryTiming = true;
    batteryRecoverySince = now;
  }
  lastBatteryRecoverySample = now;
  if (now - batteryRecoverySince < BATTERY_RECOVERY_MS) return;

  batteryLowLatched = false;
  batteryRecoveryTiming = false;
}

void protectBatteryOutput(unsigned long now)
{
  if (batteryDisconnected || dischargeOK) return;
  if (activeSource != SourceSolarBattery && transferTarget != SourceSolarBattery) return;

  setSourceRelay(SourceSolarBattery, false);
  if (activeSource == SourceSolarBattery)
  {
    if (transferTarget == SourcePEM && pemValid)
      activeSource = SourcePEM;
    else
    {
      setLoads(false);
      openSources(now);
    }
  }
  transferTarget = SourceOff;
}

// Sensor readings

bool readRegister(uint8_t addr, uint8_t reg, uint16_t &value)
{
  Wire.beginTransmission(addr);
  Wire.write(reg);

  if (Wire.endTransmission(false) != 0) return false;

  if (Wire.requestFrom(addr, (uint8_t)2) != 2) return false;

  value = ((uint16_t)Wire.read() << 8) | (uint8_t)Wire.read();

  return true;
}

bool Solar_Power_Read()
{
  uint16_t rawBus, rawShunt;

  if (!solarReady || !readRegister(0x41, 0x02, rawBus) ||
    !readRegister(0x41, 0x01, rawShunt)) return false;

  Solar_voltage = rawBus * 0.00125;
  Solar_current = (int16_t)rawShunt * 0.0000025 / Solar_shunt;
  Solar_power = Solar_voltage * Solar_current;
  return Solar_voltage <= 36.0 && fabs(Solar_current) <= Solar_max_current;
}

bool PEM_Volt_read()
{
  if (!PEM_VOLTAGE_FROM_INA)
  {
    analogRead(PEM_Voltage_Pin);
    int raw = analogRead(PEM_Voltage_Pin);
    PEM_Voltage = raw * (PEM_ADC_FULL_SCALE / 1023.0);
    return raw < 1023 && PEM_ADC_FULL_SCALE > PEM_cutoff && PEM_Voltage <= 36.0;
  }

  uint16_t rawBus;
  if (!pemReady || !readRegister(0x40, 0x02, rawBus)) return false;
  PEM_Voltage = rawBus * 0.00125;
  return PEM_Voltage <= 36.0;
}

void Battery_Volt_read(unsigned long now)
{
  bool configured = Battery_cutoff > 0.0 && Battery_recovery > Battery_cutoff &&
    Battery_ADC_FULL_SCALE > Battery_recovery;
  uint32_t sum = 0;
  bool railsOK = true;
  analogRead(Battery_Voltage_Pin); // Let the ADC settle after changing channels.

  for (int i = 0; i < 8; i++)
  {
    int raw = analogRead(Battery_Voltage_Pin);
    if (raw <= 0 || raw >= 1023) railsOK = false;
    sum += raw;
  }

  Battery_Voltage = (sum / 8.0) * (Battery_ADC_FULL_SCALE / 1023.0);
  batteryValid = configured && railsOK;
  updateBatteryRecovery(now);
  dischargeOK = batteryValid && !batteryLowLatched && Battery_Voltage > Battery_cutoff;
}

// Display and Serial Monitor

bool Data_Center_Load_Read()
{
  uint16_t rawShunt;
  analogRead(Data_Center_Voltage_Pin);
  int rawVoltage = analogRead(Data_Center_Voltage_Pin);
  Data_Center_Voltage = rawVoltage * (Data_Center_ADC_FULL_SCALE / 1023.0);
  Data_Center_Current = 0.0;
  Data_Center_Power = 0.0;

  if (!pemReady || !readRegister(0x40, 0x01, rawShunt) ||
      rawVoltage >= 1023 || Data_Center_shunt <= 0.0) return false;

  Data_Center_Current = (int16_t)rawShunt * 0.0000025 / Data_Center_shunt;
  if (fabs(Data_Center_Current) > Data_Center_max_current) return false;

  Data_Center_Power = Data_Center_Voltage * Data_Center_Current;
  return true;
}

void DATA_CENTER_LOAD_WATT()
{
  dataCenterValid = Data_Center_Load_Read();
  printMeasurements();

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(lcdState());
  lcd.setCursor(0, 1);
  lcd.print("PV:");

  if (solarValid)
    lcd.print(Solar_power, (Solar_power >= 99.9 || Solar_power <= -9.9) ? 0 : 1);
  else
    lcd.print("--");

  lcd.print(" DC:");
  if (dataCenterValid)
    lcd.print(Data_Center_Power, (Data_Center_Power >= 99.9 || Data_Center_Power <= -9.9) ? 0 : 1);
  else
    lcd.print("--");
  lcd.print("W");
}

const char* lcdState()
{
  if (!startupComplete)
  {
    if (activeSource == SourceSolarBattery) return "Startup wait";
    if (activeSource == SourcePEM) return "Startup: PEM";
    return "Start: Batt off";
  }
  if (Relay_state == PEM_FAULT && !dischargeOK)
  {
    if (!pemValid) return "PEM sensor fault";
    if (activeSource == SourcePEM)
      return lowPowerMode ? "L: PEM Low/B off" : "N: PEM Low/B off";
    return lowPowerMode ? "L: Fault wait" : "N: Fault wait";
  }
  if (Relay_state == PEM_FAULT && activeSource != SourceSolarBattery)
    return lowPowerMode ? "L: Fault wait" : "N: Fault wait";
  if (Relay_state != PEM_FAULT && lowPowerMode && !MPPT_BATTERYLESS_CONFIRMED &&
      solarValid && Solar_power >= Solar_low_day_threshold) return "L: MPPT locked";
  if (Relay_state == DAYTIME && !mpptAllowed()) return "Day: MPPT off";
  if (!solarValid && Relay_state != PEM_FAULT) return "PV sensor fault";
  if (!pemValid && Relay_state != DAYTIME && Relay_state != PEM_FAULT) return "PEM sensor fault";

  switch (Relay_state)
  {
    case DAYTIME: return lowPowerMode ? "S: Day L" : "S: Day N";
    case CLOUDY: return lowPowerMode ? "S: Cloudy L" : "S: Cloudy N";
    case NIGHTTIME: return lowPowerMode ? "S: Night L" : "S: Night N";
    case PEM_FAULT: return lowPowerMode ? "S: PEM Down L" : "S: PEM Down N";
  }
  return lowPowerMode ? "S: Unknown L" : "S: Unknown N";
}

const char* stateName()
{
  if (!startupComplete) return "Startup wait";
  switch (Relay_state)
  {
    case DAYTIME: return "Daytime";
    case CLOUDY: return "Cloudy";
    case NIGHTTIME: return "Nighttime";
    case PEM_FAULT: return "PEM Fault";
  }
  return "Unknown";
}

const char* sourceName()
{
  switch (activeSource)
  {
    case SourceSolarBattery: return batteryDisconnected ? "Solar (MPPT)" : "Solar/Battery (MPPT)";
    case SourcePEM: return "PEM";
    case SourceOff: return "OFF";
  }
  return "OFF";
}

void printMeasurements()
{
  Serial.print("Auto mode: ");
  Serial.print(lowPowerMode ? "LOW POWER" : "NORMAL");
  Serial.print(" | State: ");
  Serial.print(stateName());
  if (!startupComplete)
  {
    Serial.print(" | Startup elapsed ms: ");
    Serial.print(millis() - startupSince);
    if (!dischargeOK) Serial.print(" | Startup battery protection active");
    if (startupBatteryTransfer) Serial.print(" | Early PEM transfer");
  }
  Serial.print(" | Battery relay: ");
  Serial.print(batteryDisconnected ? "OPEN" : "CLOSED");
  if (batteryChanging) Serial.print(" (switching)");
  if (lowPowerMode && !MPPT_BATTERYLESS_CONFIRMED)
    Serial.print(" | MPPT batteryless mode NOT VERIFIED");
  Serial.print(" | Day threshold W: ");
  Serial.print(lowPowerMode ? Solar_low_day_threshold : Solar_day_threshold, 1);
  Serial.print(" | Source: ");
  Serial.print(sourceName());
  if (transferTarget != SourceOff) Serial.print(" | Transfer: 500 ms overlap");

  if (solarValid)
  {
    Serial.print(" | Solar V: "); Serial.print(Solar_voltage, 3);
    Serial.print(" | Solar A: "); Serial.print(Solar_current, 4);
    Serial.print(" | Solar W: "); Serial.print(Solar_power, 3);
  }
  else Serial.print(" | Solar W: INVALID");

  Serial.print(" | PEM V: ");
  if (pemValid) Serial.print(PEM_Voltage, 3);
  else Serial.print("INVALID");
  Serial.print(" | Battery V: ");
  if (batteryValid) Serial.print(Battery_Voltage, 3);
  else Serial.print("INVALID/UNCONFIGURED");
  Serial.print(" | Discharge permitted: "); Serial.print(dischargeOK);
  Serial.print(" | Battery lockout: "); Serial.print(batteryLowLatched);
  if (pemValid && PEM_Voltage < PEM_warning_voltage)
    Serial.print(" | WARNING: PEM below 22 V");
  if (Relay_state == PEM_FAULT && activeSource == SourcePEM && !dischargeOK)
    Serial.print(" | PEM fallback: battery unavailable");
  if (batteryRecoveryTiming)
  {
    Serial.print(" | Recovery timer (s): ");
    Serial.print((millis() - batteryRecoverySince) / 1000UL);
  }
  Serial.print(" | IT load: ");
  Serial.print(lowPowerMode ? "OFF (low power)" :
    (restoreITPending ? "OFF (waiting for transfer)" : "Normal mode"));
  if (dataCenterValid)
  {
    Serial.print(" | Data Center V: "); Serial.print(Data_Center_Voltage, 3);
    Serial.print(" | Data Center A: "); Serial.print(Data_Center_Current, 4);
    Serial.print(" | Data Center W: "); Serial.println(Data_Center_Power, 3);
    return;
  }
  Serial.println(" | Data Center power: INVALID");
}
