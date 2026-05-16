#include <OneWire.h>
#include <DallasTemperature.h>
#include <ArduinoJson.h>

// ==========================================
// 1. DEFINICIÓN DE PINES (OPTIMIZADO UNO R3)
// ==========================================
#define PIN_YF_S201      2   // FLUJO LLENADO (INT 0) - Amarillo
#define PIN_YF_B6        3   // FLUJO SALIDA (INT 1) - Amarillo
#define PIN_RELE_SALIDA  4   // RELÉ T90 - Bomba saca agua
#define PIN_RELE_LLENADO 5   // RELÉ T90 - Bomba llena agua
#define PIN_TRIG         6   // JSN-SR04T - Trig
#define PIN_ECHO         7   // JSN-SR04T - Echo
#define PIN_DS18B20      8   // TEMP - Pin Datos
#define PIN_ACS_SALIDA   A0  // CORRIENTE - Bomba Salida
#define PIN_ACS_LLENADO  A1  // CORRIENTE - Bomba Llenado

// ==========================================
// 2. CONFIGURACIÓN Y PARÁMETROS
// ==========================================
const float DIST_VACIO = 150.0;     // Nivel 0% (ajustar según tu tinaco)
const float DIST_LLENO = 20.0;      // Nivel 100% (distancia mínima sensor-agua)
const unsigned long PAUSA_SECO = 1200000; // 20 min en milisegundos

// ==========================================
// 3. VARIABLES GLOBALES
// ==========================================
OneWire oneWire(PIN_DS18B20);
DallasTemperature sensors(&oneWire);

volatile long pulsosLL = 0;
volatile long pulsosS = 0;

bool modoProteccionSeco = false;
unsigned long tiempoInicioPausa = 0;
unsigned long ultimoCalculoFlujo = 0;
unsigned long ultimaTransmision = 0;
float nivelActual = 0;

// ISR para conteo preciso de pulsos
void flujoLL_ISR() { pulsosLL++; }
void flujoS_ISR() { pulsosS++; }

void setup() {
  Serial.begin(9600); // Comunicación con ESP32
  
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_RELE_SALIDA, OUTPUT);
  pinMode(PIN_RELE_LLENADO, OUTPUT);
  
  // Interrupciones Hardware
  pinMode(PIN_YF_S201, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_YF_S201), flujoLL_ISR, RISING);
  
  pinMode(PIN_YF_B6, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_YF_B6), flujoS_ISR, RISING);
  
  sensors.begin();
}

void loop() {
  // A. ACTUALIZAR NIVEL (Sin bloquear el micro)
  nivelActual = actualizarNivel();

  // B. LÓGICA BOMBA LLENADO (50% ON - 75% OFF + PROTECCIÓN SECO)
  controlarLlenado(nivelActual);

  // C. LÓGICA BOMBA SALIDA (HISTÉRESIS 10% OFF - 20% ON)
  static bool habilitarSalida = false;
  if (nivelActual <= 10.0) {
    habilitarSalida = false; 
  } else if (nivelActual >= 20.0) {
    habilitarSalida = true; 
  }
  digitalWrite(PIN_RELE_SALIDA, habilitarSalida ? HIGH : LOW);

  // D. ENVÍO DE DATOS AL ESP32 (Cada 2 segundos)
  if (millis() - ultimaTransmision > 2000) {
    float lpmLL = calcularLPM(pulsosLL, 2000);
    float lpmS = calcularLPM(pulsosS, 2000);
    
    enviarJSON(nivelActual, habilitarSalida, lpmLL, lpmS);
    
    // Reset de contadores para la siguiente ventana de tiempo
    pulsosLL = 0;
    pulsosS = 0;
    ultimaTransmision = millis();
  }
}

// ==========================================
// 4. FUNCIONES DE LÓGICA Y CÁLCULO
// ==========================================

void controlarLlenado(float nivel) {
  static bool bombaOn = false;
  static unsigned long inicioArranque = 0;

  // Manejo de castigo por falta de flujo
  if (modoProteccionSeco) {
    if (millis() - tiempoInicioPausa >= PAUSA_SECO) {
      modoProteccionSeco = false;
    }
    digitalWrite(PIN_RELE_LLENADO, LOW);
    bombaOn = false;
    return;
  }

  // Disparo de encendido (Cae abajo del 50%)
  if (nivel < 50.0 && !bombaOn) {
    digitalWrite(PIN_RELE_LLENADO, HIGH);
    bombaOn = true;
    pulsosLL = 0;
    inicioArranque = millis();
    ultimoCalculoFlujo = millis();
  }

  // Validación de flujo ("Puchoncito" de 15s)
  if (bombaOn) {
    unsigned long tiempoTranscurrido = millis() - inicioArranque;
    
    if (tiempoTranscurrido > 15000) { // Después de los 15s iniciales
      if (millis() - ultimoCalculoFlujo > 5000) { // Checar cada 5s
        if (pulsosLL < 10) { // Si no hay flujo (se cortó el agua o aire)
          digitalWrite(PIN_RELE_LLENADO, LOW);
          bombaOn = false;
          modoProteccionSeco = true;
          tiempoInicioPausa = millis();
        }
        pulsosLL = 0; 
        ultimoCalculoFlujo = millis();
      }
    } else {
      pulsosLL = 0; // Ignorar pulsos durante el cebado
    }
  }

  // Apagado por nivel lleno (Llega al 75%)
  if (nivel >= 75.0 && bombaOn) {
    digitalWrite(PIN_RELE_LLENADO, LOW);
    bombaOn = false;
  }
}

float calcularLPM(long pulsos, int ms) {
  if (pulsos == 0) return 0.0;
  float frecuencia = pulsos / (ms / 1000.0);
  return frecuencia / 7.5; // Factor K estándar para YF-S201
}

float actualizarNivel() {
  static unsigned long ultimaLectura = 0;
  if (millis() - ultimaLectura < 100) return nivelActual;
  
  digitalWrite(PIN_TRIG, LOW); delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  
  long duracion = pulseIn(PIN_ECHO, HIGH, 30000); // 30ms timeout
  if (duracion == 0) return nivelActual; // Mantiene lectura previa si falla sensor

  float dist = duracion * 0.034 / 2;
  if (dist > 250 || dist < 2) return nivelActual; // Filtro de errores

  float porc = map(dist, DIST_VACIO, DIST_LLENO, 0, 100);
  ultimaLectura = millis();
  return constrain(porc, 0, 100);
}

float leerAmperaje(int pin) {
  float suma = 0;
  for(int i=0; i<30; i++) suma += analogRead(pin);
  float v = (suma / 30.0) * (5.0 / 1023.0);
  float a = (v - 2.5) / 0.066; // Sensibilidad para ACS712 30A
  return (abs(a) < 0.25) ? 0.0 : abs(a); // Filtro de ruido
}

void enviarJSON(float nivel, bool bSalida, float fLL, float fS) {
  StaticJsonDocument<400> doc;
  sensors.requestTemperatures();
  
  float minutosFaltan = 0;
  if (modoProteccionSeco) {
    unsigned long transcurrido = millis() - tiempoInicioPausa;
    if (PAUSA_SECO > transcurrido) {
      minutosFaltan = (PAUSA_SECO - transcurrido) / 60000.0;
    }
  }

  doc["nivel"] = (int)nivel;
  doc["temp"] = sensors.getTempCByIndex(0);
  doc["amp_ll"] = leerAmperaje(PIN_ACS_LLENADO);
  doc["fl_ll"] = fLL;
  doc["b_llenado"] = (bool)digitalRead(PIN_RELE_LLENADO);
  doc["amp_s"] = leerAmperaje(PIN_ACS_SALIDA);
  doc["fl_s"] = fS;
  doc["b_salida"] = bSalida;
  doc["alerta_seco"] = modoProteccionSeco;
  doc["reintento_min"] = minutosFaltan;
  
  serializeJson(doc, Serial);
  Serial.println(); 
}