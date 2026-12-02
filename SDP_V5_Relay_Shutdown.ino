//Note for using Relay connection
//*when the relay has a LOW signal
// Com to NC: Closed (continuity exists; current flows between COM and NC).
// Com to NO: Open (no continuity; current does not flow between COM and NO).

//*When the relay receives a HIGH signal
// com to NC: Open (the internal switch breaks the connection).
// com to NO: Closed (the internal switch makes a connection; current flows between COM and NO).

// Arduino pinout for the realys at the power side

#include <ezButton.h>
#include "INA226.h"
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_INA219.h>

//Adafruit_INA219 ina219(0x41);
LiquidCrystal_I2C lcd(0x27, 16, 2);
INA226 INA(0x40);


//Relays 1 and 2 will now be for the Solar panel and battery converter //Normally closed
//Relays 3 and 4 will now be for the PEM converters //Normally open
//Relay 5 will be for fan converter //Normally closed
//Relay 6 will be for communication converter//Normally closed
//Relay 7 will be for IT load converter //Normally closed

const int PEM_relay = 25; // Normally closed, relay 1, 2
const int Solar_Battery_relay = 27; // normaly open, relay 3, 4
const int Fan_relay = 29; // Normally closed, relay 5
const int Comm_relay = 31; // normally closed, relay 6
const int IT_relay = 33; // Normally closed, relay 7
const byte IT_Load_Pin = A1; 
const int photoPin = A2;  // Photoresistor pin
const byte Solar_Pin = A3;

// Arduino Pinout for the switches of power on/off and day/night time

//photoresistor
int Photo_R = 0;
const int light_Higher_Threshold = 750; // Adjust this cutoff value for your lighting 
const int light_Lower_Threshold = 450; // Adjust this cutoff value for your lighting 
// daytime threshold  450 - 750 cloudy operation
// lower value means more light exposure

// Voltage parameter
float IT_Voltage = 0;
float PEM_Voltage = 0;
float Solar_Battery_Voltage= 0;
// ideal reference value;
const int bus_voltage = 24;
const float PEM_cutoff = 23.9;
const float Solar_cutoff = 11.9;
float current_mA = 0;
float power_load = 0;
const float IT_R = 8.8;
const float Daytime_Op = 1.2;
// states
int Relay_state = 0; // manages the current state of the system
const int day = 1;
const int night = 2;
const int PEM_D = 3;
const int Shutdown = 4;

void setup() {
  // Initialize the output pins for the relays

  pinMode(Solar_Battery_relay, OUTPUT);
  pinMode(PEM_relay, OUTPUT);
  pinMode(Fan_relay, OUTPUT);
  pinMode(IT_relay, OUTPUT);
  pinMode(Comm_relay, OUTPUT);
  // Initialized input pin for power and day/night time

  digitalWrite(Solar_Battery_relay, LOW);//Normally closed ; LOW -> Closed; HIGH -> Open
  digitalWrite(PEM_relay, LOW);// Normally open; High -> Closed; Low -> Open
  digitalWrite(Fan_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(IT_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Comm_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open

  //LCD Initialized
  lcd.init();          // Initialize the LCD
  lcd.backlight();     // Turn on the backlight
  
  //initialize current sensor 
  //ina219.begin();
  if (!INA.begin() )
  {
    Serial.println("could not connect ina219 Current. Fix and Reboot");
  }
   Serial.begin(115200);
  Wire.begin();
  if (!INA.begin() )
  {
    Serial.println("could not connect ina226 voltage. Fix and Reboot");
  }
  INA.setMaxCurrentShunt(1, 0.002);
  Serial.println("\nBUS");
}
int i = 0;

void loop() 
{
  Relay_state = 0;// initilaized the state
  //power_switch.loop();
	if(i<=5)//half a second to initialized the system
	{
    Serial.println(i);
		Start_up();
		delay(1000);
		i=i+1;
	}
	else
	{
      PEM_Volt_read();// read voltage and store it to the global variable
      Solar_Battery_Voltage = Read_Volt(Solar_Pin);
      // read the value of the photoresister to determine operation state
      Photo_R = analogRead(photoPin);
      Serial.print("Photo Resistor: ");
      Serial.println(Photo_R);
      
      //first check is to see that the solar/battey and PEM does not have enough voltage so start shutdown
      if(Solar_Battery_Voltage < Solar_cutoff && PEM_Voltage < PEM_cutoff){
        if(Relay_state != Shutdown){
          lcd.clear();
          lcd.setCursor(0, 0); // (Column 0, Row 0)
          lcd.print("S: PEM Down");
          State_Shutdown();
          Relay_state = Shutdown;
        }
        IT_LOAD_Watt(); // print the IT load with the system state     
      }

      else if(Photo_R < light_Lower_Threshold && Solar_Battery_Voltage > Solar_cutoff){// photoresister detects sufficient sunlight, daytime operation
      // checks if we are not in daytime state, if not configurate relay to support daytime operation, if already in daytime configuration nothing needs to be change
        if(Relay_state != day){
          State_Daytime();
          Relay_state = day;
        }
        IT_LOAD_Watt(); // print the IT load with the system state        
      }

      else{// photoresister detects nighttime
        PEM_Volt_read();// read voltage and store it to the global variable
        if (PEM_Voltage >= PEM_cutoff){
      //checks if we are not in nighttime state, if not configurate relay to support nighttime operation, if already in nightime configuration nothing needs to be change
          if(Relay_state != night){
            State_nighttime();
            Relay_state = night;
            }
          IT_LOAD_Watt();
          }
          else{// Fuel cell is not providing sufficient power go to bettery/solar
            if(Relay_state != PEM_D){
            PEM_Down();
            Relay_state = PEM_D;
            }
          IT_LOAD_Watt();
          }
          
        }
	   	delay(100);
	}
  
}


//initial start up condition when turning on the circuit
void Start_up(){
  Serial.println("State: starting up Battery discharging");
  digitalWrite(Solar_Battery_relay, LOW);//Normally closed ; LOW -> Closed; HIGH -> Open
  digitalWrite(PEM_relay, HIGH);// Normally open; High -> Closed; Low -> Open
  digitalWrite(Fan_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(IT_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Comm_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  lcd.setCursor(0, 0); // (Column 0, Row 0)
  lcd.print("Start Up...");
}


void State_Daytime(){
  Serial.println("State: Daytime");
  digitalWrite(Fan_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(IT_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Comm_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open

  digitalWrite(Solar_Battery_relay, LOW); //Normally closed ; LOW -> Closed; HIGH -> Open
  delay(500); // wait 0.5 second for solar power reach acceptional voltage
  digitalWrite(PEM_relay, LOW); // Normally open; High -> Closed; Low -> Open
}

//transitioning from start up to either daytime or nighttime
void State_nighttime(){
  Serial.println("State: Nighttime");
  digitalWrite(Fan_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(IT_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Comm_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open

  digitalWrite(PEM_relay, HIGH); // Normally open; High -> Closed; Low -> Open
  delay(500); // delay for the FC to reach efficient current
  digitalWrite(Solar_Battery_relay, HIGH); // Normally closed ; LOW -> Closed; HIGH -> Open
  delay(2000);//delay so the PEM can sstabalizebefore we check again
}

void PEM_Down(){//fuel cell is down closed battery/solar relay
  Serial.println("State: Fuel Cell Down Battery/Solar Discharge");
  digitalWrite(Fan_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(IT_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Comm_relay, LOW);// Normally closed; LOW -> Closed; HIGH -> Open
  digitalWrite(Solar_Battery_relay, LOW); //Normally closed ; LOW -> Closed; HIGH -> Open
  delay(500);// delay FC to be open
  digitalWrite(PEM_relay, LOW); // Normally open; High -> Closed; Low -> Open
  
}
//Then start shutting down system
/*
Open Relay for communication
Wait 0.5 sec
Open relay for fans
Wait 3 sec
Open relay for IT load
Display on LCD System shutdown
*/
void State_Shutdown(){
  lcd.clear();
  lcd.setCursor(0, 0); // (Column 0, Row 0)
  lcd.print("S: PEM Down");
  digitalWrite(PEM_relay, HIGH);
  digitalWrite(Solar_Battery_relay, LOW);
  digitalWrite(Comm_relay, HIGH);// Normally closed; LOW -> Closed; HIGH -> Open
  delay(1000);
  digitalWrite(Fan_relay, HIGH);// Normally closed; LOW -> Closed; HIGH -> Open
  delay(3000);
  digitalWrite(IT_relay, HIGH);// Normally closed; LOW -> Closed; HIGH -> Open
  delay(1000);
  digitalWrite(Solar_Battery_relay, HIGH);
  delay(1000);
  digitalWrite(PEM_relay, LOW);
  
  //digitalWrite(Solar_Battery_relay, LOW);//Normally closed ; LOW -> Closed; HIGH -> Open
  //digitalWrite(PEM_relay, LOW);// Normally open; High -> Closed; Low -> Open
}

float Read_Volt(byte POS){
  float relay = analogRead(POS);
  float volt = relay * (25 / 1023.0) ;// change denomitanor 
  Serial.print(" Voltage: ");
  Serial.println(volt);
  return volt;
}

int Photo_R_Value(){// can be ommited and added to main code
  return analogRead(photoPin);
}


void PEM_Volt_read(){
  Serial.print("PEM Voltage relay: ");
  PEM_Voltage = INA.getBusVoltage();
  Serial.println( PEM_Voltage, 3);
}

void IT_LOAD_Watt(){
  //current_mA = ina219.getCurrent_mA();
  IT_Voltage = Read_Volt(IT_Load_Pin);
  power_load = IT_Voltage * IT_Voltage / IT_R;
  //power_load = (current_mA * IT_Voltage)*1000;
  lcd.clear();
  lcd.setCursor(0, 0); // (Column 0, Row 0)
  if (Relay_state == day){
    power_load = power_load * Daytime_Op;
    lcd.print("S: Day");
    lcd.setCursor(0, 1); // (Column 0, Row 0)
    lcd.print("IT Load: ");
    lcd.print(power_load, 2);
    lcd.print("W"); 
  }
  else if (Relay_state == night){
    Photo_R = Photo_R_Value();
    if(Photo_R >= light_Lower_Threshold && Photo_R < light_Higher_Threshold){
      lcd.print("S: Cloudy");
      lcd.setCursor(0, 1); // (Column 0, Row 0)
      lcd.print("IT Load: ");
      lcd.print(power_load, 2);
      lcd.print("W"); 
    }
    else{
      lcd.print("S: Night");
      lcd.setCursor(0, 1); // (Column 0, Row 0)
      lcd.print("IT Load: ");
      lcd.print(power_load, 2);
      lcd.print("W"); 
    }
  }
  else if(Relay_state == PEM_D){
    lcd.print("S: PEM Down");
    lcd.setCursor(0, 1); // (Column 0, Row 0)
    lcd.print("IT Load: ");
    lcd.print(power_load, 2);
    lcd.print("W"); 
  }
  else{
    lcd.print("System Down!!!");
  }
  Serial.print("Power: ");
  Serial.println(power_load, 4);
  Serial.print("IT Voltage: ");
  Serial.println(IT_Voltage,3);
}
