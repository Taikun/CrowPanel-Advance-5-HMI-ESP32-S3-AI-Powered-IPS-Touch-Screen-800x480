#include <WiFi.h>
#include <HTTPClient.h>
#include <Arduino_JSON.h>
#include <esp_wifi.h>
#include <Adafruit_GFX.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include "Board.h"
#include "panel_config.h"

constexpr uint32_t FETCH_MS=600000;
constexpr uint16_t BG=0x0864, CARD=0x10E7, BORDER=0x21AA, WHITE=0xF7BF;
constexpr uint16_t MUTED=0x8CB4, TEAL=0x3659, GREEN=0x5E75, AMBER=0xFDC8, RED=0xFA49;
constexpr uint16_t RED_BG=0x4807, GREEN_BG=0x0948;
enum Page { SUMMARY, ALARMS, BATTERIES };
AdvanceBoard board;
ScreenCanvas &g=board.canvas;
JSONVar data;
Page page=SUMMARY;
bool haveData=false, busy=false, dirty=true;
String errorMessage="Conectando con Core01", updated="Sin lectura";
uint32_t lastFetch=0, lastTouchPoll=0;
struct FetchResult { int code; char body[8193]; char error[96]; };
struct WiFiSetup { char ssid[33]; char password[65]; };
QueueHandle_t results;
QueueHandle_t wifiSetupQueue;
TaskHandle_t networkTask;

String field(JSONVar &obj, const char *key, const String &fallback="") {
  return JSON.typeof(obj[key])=="string" ? String((const char*)obj[key]) : fallback;
}
double number(JSONVar &obj, const char *key, double fallback=0) {
  return JSON.typeof(obj[key])=="number" ? (double)obj[key] : fallback;
}
bool jsonFlag(JSONVar &obj, const char *key) {
  return JSON.typeof(obj[key])=="boolean" && (bool)obj[key];
}
String ascii(String value) {
  String clean;
  for (size_t i=0;i<value.length();i++) if (value[i]>=32 && value[i]<=126) clean+=value[i];
  return clean;
}
void label(int x,int y,String value,uint16_t color=MUTED,const GFXfont *font=&FreeSans9pt7b) {
  g.setFont(font); g.setTextSize(1); g.setTextColor(color); g.setCursor(x,y); g.print(ascii(value));
}
int textWidth(const String &value,const GFXfont *font=&FreeSans9pt7b) {
  g.setFont(font); int16_t x,y; uint16_t w,h; g.getTextBounds(value,0,0,&x,&y,&w,&h); return w;
}
String fit(String value,int width,const GFXfont *font=&FreeSans9pt7b) {
  value=ascii(value);
  if (textWidth(value,font)<=width) return value;
  while (value.length() && textWidth(value+"...",font)>width) value.remove(value.length()-1);
  return value+"...";
}
void panel(int x,int y,int w,int h,uint16_t color=CARD) { g.fillRoundRect(x,y,w,h,12,color); }
void pill(int x,int y,int w,const String &value,uint16_t color,uint16_t background=CARD) {
  g.fillRoundRect(x,y,w,25,9,background);
  label(x+(w-textWidth(value))/2,y+18,value,color);
}
int alarmCount() { return haveData ? (int)number(data,"alarm_count") : 0; }
uint16_t levelColor(double value,double warning=85) { return value>=warning ? RED : value>=warning-15 ? AMBER : TEAL; }
void bar(int x,int y,int w,int h,double value,uint16_t color) {
  g.fillRoundRect(x,y,w,h,h/2,BORDER);
  int fill=constrain((int)(w*value/100.0),0,w);
  if (fill>0) g.fillRoundRect(x,y,fill,h,min(h/2,fill/2),color);
}

void header() {
  label(22,40,"Core01",WHITE,&FreeSansBold24pt7b);
  label(24,62,"SERVIDOR + HOME ASSISTANT",MUTED);
  label(366,31,updated,WHITE);
  label(366,53,"Datos cada 10 min",MUTED);
  bool wifi=WiFi.status()==WL_CONNECTED;
  pill(538,17,112,wifi?"Wi-Fi OK":"Sin Wi-Fi",wifi?GREEN:AMBER);
  panel(666,15,118,44,busy?BORDER:TEAL);
  label(676,43,busy?"Leyendo...":"Actualizar",busy?WHITE:BG,&FreeSansBold9pt7b);
}
void banner() {
  bool alert=alarmCount()>0;
  g.fillRoundRect(16,79,768,32,9,alert?RED_BG:haveData?GREEN_BG:CARD);
  g.fillCircle(32,95,4,alert?RED:haveData?GREEN:AMBER);
  String message=!haveData ? errorMessage : alert ? String(alarmCount())+" alarmas prioritarias - toca para verlas" : "Sin alarmas activas en la ultima lectura";
  label(46,101,fit(message,710),alert?RED:haveData?GREEN:AMBER);
}
void tabs() {
  const char *names[]={"Resumen","Alarmas","Baterias HA"};
  for (int i=0;i<3;i++) {
    int x=16+i*260;
    bool active=page==i;
    panel(x,425,248,43,active?TEAL:CARD);
    uint16_t color=active?BG:WHITE;
    label(x+17,453,names[i],color,&FreeSansBold12pt7b);
    if (i==ALARMS && alarmCount()>0) {
      String n=String(alarmCount());
      g.fillCircle(x+222,447,12,RED);
      label(x+222-textWidth(n)/2,453,n,WHITE,&FreeSansBold9pt7b);
    }
  }
}
void footer() {
  char text[100];
  snprintf(text,sizeof(text),"Datos cada 10 min  |  %s",
           alarmCount()>0?"Alarmas destacadas / cambio manual":"Cambio de pestana manual");
  label(22,416,text,MUTED);
  if (!board.hasTouch()) label(590,416,"Tactil no detectado",AMBER);
}
void noData() {
  panel(16,127,768,267);
  label(44,179,busy?"Preparando tu panel":"No hay datos actuales",WHITE,&FreeSansBold18pt7b);
  label(44,219,fit(errorMessage,690,&FreeSansBold12pt7b),AMBER,&FreeSansBold12pt7b);
  label(44,257,"Puedes usar Actualizar para repetir la consulta.",MUTED);
  label(44,292,"El panel conserva la fecha de la ultima lectura valida.",MUTED);
}
void metric(int index,const String &title,const String &value,const String &detail,double amount,uint16_t color) {
  int x=16+index*195;
  panel(x,126,183,108);
  label(x+15,148,title,MUTED,&FreeSansBold9pt7b);
  label(x+13,187,value,WHITE,&FreeSansBold24pt7b);
  label(x+15,209,fit(detail,154),MUTED);
  bar(x+15,219,153,5,amount,color);
}
void summary() {
  double cpu=number(data,"cpu_percent"),ram=number(data,"ram_percent"),disk=number(data,"disk_percent");
  double temp=number(data,"temp_c",-1);
  int hours=(int)number(data,"uptime_hours");
  metric(0,"CPU",String(cpu,0)+"%","Carga del procesador",cpu,levelColor(cpu,95));
  metric(1,"MEMORIA",String(ram,0)+"%",String(number(data,"ram_used_gb"),1)+" / "+String(number(data,"ram_total_gb"),1)+" GB",ram,levelColor(ram,90));
  metric(2,"DISCO",String(disk,0)+"%",String(number(data,"disk_used_gb"),0)+" / "+String(number(data,"disk_total_gb"),0)+" GB",disk,levelColor(disk));
  metric(3,"CPU / ENCENDIDO",temp<0?"N/D":String(temp,0)+" C",String(hours/24)+"d "+String(hours%24)+"h encendido",temp<0?0:temp,levelColor(temp,80));
  panel(16,246,768,151);
  label(32,269,"CONTENEDORES",WHITE,&FreeSansBold9pt7b);
  label(460,269,String((int)number(data,"running"))+" activos / "+String((int)number(data,"stopped"))+" detenidos",MUTED);
  if (!jsonFlag(data,"docker_ok")) { label(32,315,"Docker no disponible",AMBER); return; }
  JSONVar rows=data["containers"];
  if (JSON.typeof(rows)!="array") return;
  for (int i=0;i<rows.length() && i<10;i++) {
    int x=32+(i/5)*382, y=292+(i%5)*23;
    JSONVar row=rows[i];
    String state=field(row,"status","N/D");
    uint16_t color=state=="OK" || state=="UP"?GREEN:state=="UNHEALTHY" || state=="DEAD" || state=="RESTARTING"?RED:MUTED;
    g.fillCircle(x+3,y-5,3,color);
    label(x+15,y,fit(field(row,"name"),227),WHITE);
    label(x+252,y,fit(state,95,&FreeSansBold9pt7b),color,&FreeSansBold9pt7b);
  }
}
void batteries() {
  JSONVar ha=data["ha"];
  panel(16,126,768,271);
  label(32,154,"BATERIAS MAS BAJAS",WHITE,&FreeSansBold12pt7b);
  if (JSON.typeof(ha)!="object" || !jsonFlag(ha,"ok")) {
    label(32,214,"Home Assistant no entrega datos actuales",AMBER,&FreeSansBold12pt7b);
    label(32,249,"Comprueba el servicio y su configuracion en Core01.",MUTED); return;
  }
  label(450,154,String((int)number(ha,"battery_count"))+" dispositivos / 10 mas bajos",MUTED);
  JSONVar rows=ha["batteries"];
  if (JSON.typeof(rows)!="array" || rows.length()==0) { label(32,215,"No hay sensores de bateria en porcentaje.",MUTED); return; }
  for (int i=0;i<rows.length() && i<10;i++) {
    int x=32+(i/5)*382, y=192+(i%5)*42;
    JSONVar row=rows[i]; double value=number(row,"percent");
    uint16_t color=value<=10?RED:value<=20?AMBER:TEAL;
    label(x,y,fit(field(row,"name"),270),WHITE);
    String percent=String(value,0)+"%";
    label(x+302,y,percent,color,&FreeSansBold12pt7b);
    bar(x,y+9,330,6,value,color);
  }
}
void alarms() {
  if (!alarmCount()) {
    panel(16,126,768,271);
    g.drawCircle(86,220,35,GREEN); g.drawLine(69,220,81,233,GREEN); g.drawLine(81,233,106,205,GREEN);
    label(147,210,"Todo en orden",GREEN,&FreeSansBold24pt7b);
    label(149,246,"Sin alarmas activas en la ultima lectura de Core01 y HA.",MUTED);
    label(149,284,"Los avisos se destacan en la franja superior.",MUTED);
    return;
  }
  JSONVar rows=data["alarms"];
  if (JSON.typeof(rows)!="array") return;
  for (int i=0;i<rows.length() && i<6;i++) {
    int x=16+(i%2)*390, y=126+(i/2)*93;
    JSONVar row=rows[i]; bool critical=field(row,"severity")=="critical";
    uint16_t color=critical?RED:AMBER;
    panel(x,y,378,84,critical?RED_BG:CARD);
    g.fillRoundRect(x,y,5,84,2,color);
    label(x+17,y+23,field(row,"source")+" / "+(critical?"CRITICA":"AVISO"),color,&FreeSansBold9pt7b);
    label(x+17,y+48,fit(field(row,"title"),342,&FreeSansBold12pt7b),WHITE,&FreeSansBold12pt7b);
    label(x+17,y+70,fit(field(row,"detail"),342),MUTED);
  }
}
void render() {
  if (!board.prepareFrame()) return;
  g.fillScreen(BG); header(); banner();
  if (!haveData) noData();
  else if (page==SUMMARY) summary();
  else if (page==BATTERIES) batteries();
  else alarms();
  footer(); tabs(); dirty=!board.show();
  if (!dirty) Serial.printf("LCD_PAGE=%d data=%d alarms=%d\n",page,haveData,alarmCount());
}

bool waitForWiFi(uint32_t duration) {
  uint32_t start=millis();
  while (WiFi.status()!=WL_CONNECTED && millis()-start<duration) vTaskDelay(pdMS_TO_TICKS(100));
  return WiFi.status()==WL_CONNECTED;
}
bool connectWiFi() {
  if (WiFi.status()==WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true);
  wifi_config_t config={};
  if (esp_wifi_get_config(WIFI_IF_STA,&config)==ESP_OK && config.sta.ssid[0]) {
    Serial.println("WIFI_SAVED_PRESENT"); WiFi.begin();
    if (waitForWiFi(15000)) return true;
  }
  return false;
}
void networkWorker(void *) {
  static FetchResult result;
  for (;;) {
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    memset(&result,0,sizeof(result));
    result.code=-1;
    WiFiSetup setup={};
    bool connected;
    if (xQueueReceive(wifiSetupQueue,&setup,0)==pdTRUE) {
      WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true); WiFi.disconnect(false,false);
      WiFi.begin(setup.ssid,setup.password);
      memset(&setup,0,sizeof(setup));
      connected=waitForWiFi(20000);
      Serial.println(connected?"WIFI_SETUP_CONNECTED":"WIFI_SETUP_FAILED");
    } else connected=connectWiFi();
    if (!connected) {
      strlcpy(result.error,"No se pudo conectar a la red Wi-Fi",sizeof(result.error));
    } else {
      Serial.print("WIFI_CONNECTED IP="); Serial.println(WiFi.localIP());
      HTTPClient http; http.setConnectTimeout(5000); http.setTimeout(8000);
      http.begin(PANEL_URL); http.addHeader("Authorization",String("Bearer ")+PANEL_TOKEN);
      result.code=http.GET();
      if (result.code==200 && http.getSize()<=8192) {
        String body=http.getString();
        if (body.length()<=8192) strlcpy(result.body,body.c_str(),sizeof(result.body));
        else strlcpy(result.error,"Respuesta demasiado grande",sizeof(result.error));
      } else snprintf(result.error,sizeof(result.error),"Core01 no responde (HTTP %d)",result.code);
      http.end();
    }
    Serial.printf("CORE01_HTTP=%d\n",result.code);
    xQueueOverwrite(results,&result);
  }
}
void requestFetch() {
  if (busy) return;
  busy=true; lastFetch=millis(); dirty=true;
  xTaskNotifyGive(networkTask);
  Serial.println("FETCH_REQUEST interval_seconds=600");
}
void acceptResult(FetchResult &result) {
  busy=false;
  JSONVar parsed=JSON.parse(result.body);
  if (result.code!=200 || result.error[0] || JSON.typeof(parsed)!="object" ||
      number(parsed,"version")!=1 || JSON.typeof(parsed["containers"])!="array" ||
      JSON.typeof(parsed["cpu_percent"])!="number" || JSON.typeof(parsed["updated"])!="string") {
    haveData=false; errorMessage=result.error[0]?result.error:"Respuesta de Core01 no valida";
    dirty=true; return;
  }
  data=parsed; haveData=true; updated=field(data,"updated");
  dirty=true;
  JSONVar ha=data["ha"];
  Serial.printf("DATA_OK running=%d batteries=%d alarms=%d\n",(int)number(data,"running"),
                (int)number(ha,"battery_count"),alarmCount());
}
void handleTap(int x,int y) {
  if (y>=15 && y<=60 && x>=666) { requestFetch(); return; }
  if (y>=79 && y<=111 && alarmCount()>0) { page=ALARMS; dirty=true; return; }
  if (y>=425 && y<=468 && x>=16) {
    int tab=(x-16)/260;
    if (tab<3) { page=(Page)tab; dirty=true; }
  }
}
void provisionWiFi() {
  String line=Serial.readStringUntil('\n');
  JSONVar config=JSON.parse(line);
  WiFiSetup setup={};
  String ssid=field(config,"ssid"), password=field(config,"password");
  if (busy) { Serial.println("WIFI_SETUP_BUSY"); return; }
  if (ssid.length()==0 || ssid.length()>32 || password.length()>64) { Serial.println("WIFI_SETUP_INVALID"); return; }
  strlcpy(setup.ssid,ssid.c_str(),sizeof(setup.ssid));
  strlcpy(setup.password,password.c_str(),sizeof(setup.password));
  xQueueOverwrite(wifiSetupQueue,&setup);
  memset(&setup,0,sizeof(setup));
  Serial.println("WIFI_SETUP_ACCEPTED");
  requestFetch();
}
void setup() {
  Serial.begin(115200); delay(400);
  Serial.println("ADVANCE_CORE01 v1");
  if (!board.begin()) { Serial.println("BOARD_INIT_FAILED"); while(true) delay(1000); }
  results=xQueueCreate(1,sizeof(FetchResult));
  wifiSetupQueue=xQueueCreate(1,sizeof(WiFiSetup));
  if (!results || !wifiSetupQueue || xTaskCreatePinnedToCore(networkWorker,"core01-http",16384,nullptr,1,&networkTask,0)!=pdPASS) {
    errorMessage="No se pudo iniciar el lector de red"; render(); while(true) delay(1000);
  }
  requestFetch(); render();
  Serial.println("LCD_UI_READY");
}
void loop() {
  static FetchResult result;
  if (Serial.available()) {
    char command=Serial.read();
    if (command>='1' && command<='3') handleTap(30+(command-'1')*260,445);
    else if (command=='u') requestFetch();
    else if (command=='W') provisionWiFi();
    else if (command=='P') board.setPixelClock(Serial.readStringUntil('\n').toInt());
    else if (command=='d') {
      Serial.println("FRAME_BEGIN 768000");
      Serial.write((const uint8_t *)board.displayedPixels(),800*480*2);
      Serial.println("\nFRAME_END");
    }
  }
  if (xQueueReceive(results,&result,0)==pdTRUE) acceptResult(result);
  uint32_t now=millis();
  static bool wasConnected=false;
  bool connected=WiFi.status()==WL_CONNECTED;
  if (connected!=wasConnected) { wasConnected=connected; dirty=true; }
  if (!busy && now-lastFetch>=FETCH_MS) requestFetch();
  if (now-lastTouchPoll>=25) {
    lastTouchPoll=now; int x,y;
    if (board.tap(x,y)) handleTap(x,y);
  }
  if (dirty) render();
  delay(5);
}
