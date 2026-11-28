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

Adafruit_INA219 ina219(0x41);
LiquidCrystal_I2C lcd(0x27, 16, 2);
INA226 INA(0x40);
ezButton power_switch(3);


const int Fuel_Cell_relay = 25;
const int Solar_relay = 27;
const byte IT_Load_Pin = A0; 
const byte FC_Pin = A1;
const int photoPin = A2;  // Photoresistor pin
const byte Solar_Pin = A3;

// Arduino Pinout for the switches of power on/off and day/night time

//photoresistor
int Photo_R = 0;
const int light_threshold = 350; // Adjust this cutoff value for your lighting 
// lower value means more light exposure

// Voltage parameter
float IT_Voltage;
float Fuel_Cell_Voltage;
float Solar_Voltage;
// ideal reference value;
const int bus_voltage = 24;
const float cutoff_voltage = 23.9;
const float Solar_cutoff = 11.8;
float current_mA = 0;
float power_load = 0;

// states
int Relay_state = 0; // manages the current state of the system
const int day = 1;
const int night = 2;
const int FC_D = 3;

void setup() {
  // Initialize the output pins for the relays

  pinMode(Solar_relay, OUTPUT);
  pinMode(Fuel_Cell_relay, OUTPUT);

  // Initialized input pin for power and day/night time

  // Have the relays open for Com to NO: Set the relay signal to low for open
  digitalWrite(Solar_relay, LOW);//HIGH IS OPEN; LOW IS CLOSED
  digitalWrite(Fuel_Cell_relay, LOW);// LOW IS OPEN;  HIGH IS CLOSED
  
  //LCD Initialized
  lcd.init();          // Initialize the LCD
  lcd.backlight();     // Turn on the backlight
  
  //initialize current sensor 
  ina219.begin();

  power_switch.setDebounceTime(50);

  Serial.begin(115200);
  Wire.begin();
  if (!INA.begin() )
  {
    Serial.println("could not connect. Fix and Reboot");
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
		delay(100);
		i=i+1;
	}
	else
	{
    power_switch.loop();
    Serial.println(power_switch.getState());
    while(power_switch.getState() == LOW){ // switch power is on

      // read the value of the photoresister to determine operation state
      Photo_R = analogRead(photoPin);
      Serial.print("Photo Resistor: ");
      Serial.println(Photo_R);

      if(Photo_R < light_threshold){// photoresister detects sufficient sunlight, daytime operation
      // checks if we are not in daytime state, if not configurate relay to support daytime operation, if already in daytime configuration nothing needs to be change
        if(Relay_state != day){
          State_Daytime();
          Relay_state = day;
        }
        IT_LOAD_Watt(); // print the IT load with the system state        
      }

      else{// photoresister detects nighttime
        Fuel_Cell_Volt_read();// read voltage and store it to the global variable
        if (Fuel_Cell_Voltage >= cutoff_voltage){
      //checks if we are not in nighttime state, if not configurate relay to support nighttime operation, if already in nightime configuration nothing needs to be change
          if(Relay_state != night){
            State_nighttime();
            Relay_state = night;
            }
          IT_LOAD_Watt();
          }
          else{// Fuel cell is not providing sufficient power go to bettery/solar
            if(Relay_state != FC_D){
            FC_Down();
            Relay_state = FC_D;
            }
          IT_LOAD_Watt();
          }
          
        }
	   	delay(100);
      power_switch.loop();
      Serial.println(power_switch.getState());
    }// end of while loop when the power is on
    // print out the state for power and time to verify the switch are working 
    //delay(1000);// delay can be remove add more time if needed to verify time switching 
	}
  
}


//initial start up condition when turning on the circuit
void Start_up(){
  Serial.println("State: starting up Battery discharging");
  digitalWrite(Solar_relay, HIGH); // closed
  digitalWrite(Fuel_Cell_relay, LOW); // OPEN
  lcd.setCursor(0, 0); // (Column 0, Row 0)
  lcd.print("Start Up...");
}


void State_Daytime(){
  Serial.println("State: daytime");
  digitalWrite(Solar_relay, HIGH); // high->closed, low-> open
  delay(500); // wait 0.5 second for solar power reach acceptional voltage
  digitalWrite(Fuel_Cell_relay, LOW); // high- closed, low - open
}

//transitioning from start up to either daytime or nighttime
void State_nighttime(){
  Serial.println("State: nighttime");
  digitalWrite(Fuel_Cell_relay, HIGH); // closed
  delay(500); // delay for the FC to reach efficient current
  digitalWrite(Solar_relay, LOW); // open
}

void FC_Down(){//fuel cell is down closed battery/solar relay
  Serial.println("State: Fuel Cell Down Battery/Solar Discharge");
  digitalWrite(Solar_relay, HIGH); // high closed low open
  delay(500);// delay FC to be open
  digitalWrite(Fuel_Cell_relay, LOW); // open
  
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


void Fuel_Cell_Volt_read(){
  Serial.println("Fuel Cell Voltage relay: ");
  Fuel_Cell_Voltage = INA.getBusVoltage();
  Serial.println( Fuel_Cell_Voltage, 3);
}

void IT_LOAD_Watt(){
  current_mA = ina219.getCurrent_mA();
  Fuel_Cell_Volt_read();
  power_load = (current_mA * Fuel_Cell_Voltage)/ 1000;
  lcd.clear();
  lcd.setCursor(0, 0); // (Column 0, Row 0)
  if (Relay_state == day){
    lcd.print("S: Day");
  }
  else if (Relay_state == night){
    lcd.print("S: Night");
  }
  else{
    lcd.print("S: FCD");
  }
  lcd.setCursor(0, 1); // (Column 0, Row 0)
  lcd.print("IT Load: ");
  lcd.print(power_load, 2);
  lcd.print("W");
}
