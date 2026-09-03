#include <iostream>
#include <vector>
#include <map>
#include <math.h>
#include <string>
#include <sstream>
#include <fstream>
#include <cstdio>
#include <queue>
#include <mutex>
#include <atomic>
#include <thread>
#include <ctime>
#include <filesystem>
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#define NOUSER
#include <windows.h>
#include "raylib.h"

using namespace std;

string page = "menu";
Texture2D mapa_info, mapa_piso1;
float GX1 = 99999999, GY1 = 99999999, GX2 = 99999999, GY2 = 99999999;
Texture2D profe[11];
const float vel_act = 0.085f; // velocidad de animacion del profe (frames por segundo)

// ============================================================
//  2do PISO: home2 + 8 aulas de matematicas (Niv_1 .. Niv_8)
// ============================================================
// home1 abre, ademas de la salida a "info" que ya tenia, unas escaleras
// hacia este 2do piso. home2 tiene 8 puertas (una por aula de nivel) y
// sus propias escaleras de vuelta a home1.
Texture2D mapa_home2;
Texture2D mapa_aula[8]; // assets/img/mapas/aula1.png .. aula8.png (indice 0 = Niv_1)

// Offset de camara guardado por escena (mismo patron que GX1/GY1, GX2/GY2),
// para que al volver a home2/aula el jugador aparezca donde se quedo.
float GXH2 = 99999999, GYH2 = 99999999;
float GXAula[8] = {99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f};
float GYAula[8] = {99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f, 99999999.0f};

// Escaleras que cambian de piso SOLAS (sin tecla E) al pisarlas. Este
// booleano evita que el cambio se dispare en bucle mientras el jugador
// sigue parado sobre el rectangulo: se pone en false justo al disparar
// el cambio, y solo vuelve a true cuando el jugador ya deja de pisar el
// rectangulo (revisado en la escena de destino). Empieza en true.
bool puedeCambiarPiso = true;

// A que "page" debe volver el ESC de clase(). Por defecto "info" (aula
// principal); cada aula de nivel lo pone en "aulaN" justo antes de entrar
// a su propia clase, y se restaura a "info" al entrar a la clase principal.
string paginaRetornoClase = "info";

// ============================================================
//  SPRITES DEL JUGADOR (hitbox + animacion de 4 frames x 4 perspectivas)
// ============================================================
// El Rectangle "player" de cada escena sigue siendo solo la hitbox
// (para colisiones); lo que se dibuja encima es uno de estos sprites,
// elegido segun la ultima tecla de direccion presionada (W/A/S/D) y,
// si el jugador se esta moviendo, el frame de animacion (0..3).
// Rutas: assets/img/sprites/player/{W,A,S,D}/{1,2,3,4}.png
Texture2D playerW[4], playerA[4], playerS[4], playerD[4];
char lastDir = 'W';                         // ultima tecla de direccion presionada (por defecto: abajo)
const float PLAYER_ANIM_SPEED = 0.15f;      // velocidad de animacion del jugador (frames por segundo)
const float PLAYER_DRAW_SCALE_MULT = 0.75f; // multiplicador extra sobre MAP_SCALE_BASE (5x -> 2.5x)

Texture2D ClaseFondo, Pizarra, Dialogo;

// =====================================================================================
// IA DE LA CLASE (IPC C++ <-> Python, ver ia_mind.py) — mismo protocolo que ya usabas:
//
//   Python -> C++ (una linea por mensaje):
//       READY                 -> el proceso de Python esta listo
//       ERROR:<mensaje>       -> algo fallo al iniciar o al responder
//       RESPUESTA:<texto>     -> texto plano SIN formulas (puede traer "\n" literales)
//       PIZARRA:<ruta_png>    -> ruta al PNG que matplotlib genero con las formulas
//                                ($$...$$) de esa respuesta; reemplaza la imagen anterior.
//
//   C++ -> Python: una linea de texto por mensaje del alumno.
//   Salir de la clase se hace con ESC: eso guarda el progreso (avanza a la
//   siguiente leccion), cierra el proceso de Python actual con el comando
//   "EXIT" y limpia el estado de la escena. Asi, la proxima vez que el
//   alumno entra a "clase" arranca un proceso de Python nuevo con el
//   siguiente tema, sin necesidad de cerrar y volver a abrir el juego.
// =====================================================================================

static const char *COMANDO_PYTHON = "venv\\Scripts\\python.exe -u ia_mind.py"; // se ejecuta con cwd = IA\

struct PythonProcess
{
    HANDLE hProcess = NULL;
    HANDLE hStdinWrite = NULL;
    HANDLE hStdoutRead = NULL;

    // Buffer de lectura del pipe (ver leer() mas abajo): se rellena de a
    // bloques en vez de con un ReadFile por caracter, para no hacer miles
    // de syscalls por cada respuesta larga de la IA.
    string bufferLectura;
    size_t bufferPos = 0;
};

// Diagnostico del ultimo fallo al arrancar Python (CreateProcess), para poder
// mostrar la causa real en el dialogo en vez de un mensaje generico.
string ultimoErrorPython;

// Convierte los "\n" literales que envia Python en saltos de linea reales y limpia caracteres problematicos.
string decodificar(const string &texto)
{
    string resultado;
    for (size_t i = 0; i < texto.size(); i++)
    {
        if (texto[i] == '\\' && i + 1 < texto.size() && texto[i + 1] == 'n')
        {
            resultado += '\n';
            i++;
        }
        else if (texto[i] == '`')
        {
            // Ignorar comillas invertidas / backticks si llegaran a pasarse
            continue;
        }
        else
        {
            resultado += texto[i];
        }
    }
    return resultado;
}

PythonProcess *init_python()
{
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;

    HANDLE hStdoutRead = NULL;
    HANDLE hStdoutWrite = NULL;
    HANDLE hStdinRead = NULL;
    HANDLE hStdinWrite = NULL;

    if (!CreatePipe(&hStdoutRead, &hStdoutWrite, &sa, 0))
    {
        ultimoErrorPython = "CreatePipe (stdout) fallo (codigo " + to_string(GetLastError()) + ")";
        return nullptr;
    }
    if (!SetHandleInformation(hStdoutRead, HANDLE_FLAG_INHERIT, 0))
    {
        ultimoErrorPython = "SetHandleInformation (stdout) fallo (codigo " + to_string(GetLastError()) + ")";
        CloseHandle(hStdoutRead);
        CloseHandle(hStdoutWrite);
        return nullptr;
    }
    if (!CreatePipe(&hStdinRead, &hStdinWrite, &sa, 0))
    {
        ultimoErrorPython = "CreatePipe (stdin) fallo (codigo " + to_string(GetLastError()) + ")";
        CloseHandle(hStdoutRead);
        CloseHandle(hStdoutWrite);
        return nullptr;
    }
    if (!SetHandleInformation(hStdinWrite, HANDLE_FLAG_INHERIT, 0))
    {
        ultimoErrorPython = "SetHandleInformation (stdin) fallo (codigo " + to_string(GetLastError()) + ")";
        CloseHandle(hStdoutRead);
        CloseHandle(hStdoutWrite);
        CloseHandle(hStdinRead);
        CloseHandle(hStdinWrite);
        return nullptr;
    }

    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};

    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hStdinRead;
    si.hStdOutput = hStdoutWrite;
    si.hStdError = hStdoutWrite;

    // Todo lo de Python (venv\, ia_mind.py, pizarra\, .env, etc.) vive dentro
    // de la carpeta "IA\", junto al .exe.
    //
    // IMPORTANTE (gotcha de la API de Windows): lpCurrentDirectory (el
    // ultimo parametro de CreateProcessA) SOLO fija el directorio de trabajo
    // del proceso hijo una vez que ya arranco. Windows NO lo usa para
    // *buscar* el ejecutable cuando el comando trae una ruta relativa —
    // esa busqueda se hace relativa al directorio de trabajo actual de
    // QUIEN LLAMA (nuestro propio juego), que no siempre es la carpeta del
    // proyecto (si el .exe se lanza desde el IDE, una terminal en otro
    // lado, un acceso directo con "Iniciar en" distinto, etc.). Por eso
    // antes fallaba con codigo 2 (ERROR_FILE_NOT_FOUND) aun con el venv
    // instalado correctamente: se buscaba "venv\Scripts\python.exe" en el
    // cwd de quien lanzo el juego, no en IA\.
    //
    // La solucion es armar la ruta COMPLETA (absoluta) al python.exe usando
    // rutaBase, en vez de depender de una ruta relativa + cwd.
    char rutaExe[MAX_PATH];
    GetModuleFileNameA(NULL, rutaExe, MAX_PATH);
    string rutaBase = rutaExe;

    size_t barra = rutaBase.find_last_of("\\/");

    if (barra != string::npos)
        rutaBase = rutaBase.substr(0, barra);

    string iaScript = rutaBase + "\\IA\\ia_mind.py";
    string venvPython = rutaBase + "\\IA\\.venv\\python.exe";
    string venvScriptsPython = rutaBase + "\\IA\\.venv\\Scripts\\python.exe";
    string pyinstallerExe1 = rutaBase + "\\IA\\ia_mind\\ia_mind.exe";
    string pyinstallerExe2 = rutaBase + "\\IA\\ia_mind.exe";

    string cmdStr = "";
    string dirTrabajo = rutaBase + "\\IA";

    if (GetFileAttributesA(venvPython.c_str()) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(iaScript.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        cmdStr = "\"" + venvPython + "\" \"" + iaScript + "\"";
    }
    else if (GetFileAttributesA(venvScriptsPython.c_str()) != INVALID_FILE_ATTRIBUTES &&
             GetFileAttributesA(iaScript.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        cmdStr = "\"" + venvScriptsPython + "\" \"" + iaScript + "\"";
    }
    else if (GetFileAttributesA(pyinstallerExe1.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        cmdStr = "\"" + pyinstallerExe1 + "\"";
        dirTrabajo = rutaBase;
    }
    else if (GetFileAttributesA(pyinstallerExe2.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        cmdStr = "\"" + pyinstallerExe2 + "\"";
        dirTrabajo = rutaBase;
    }
    else if (GetFileAttributesA(iaScript.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        cmdStr = "python \"" + iaScript + "\"";
    }
    else
    {
        ultimoErrorPython = "No se encontro la IA portable en: " + venvPython +
                            " ni el script en: " + iaScript;
        CloseHandle(hStdoutRead);
        CloseHandle(hStdoutWrite);
        CloseHandle(hStdinRead);
        CloseHandle(hStdinWrite);
        return nullptr;
    }

    vector<char> cmd(cmdStr.begin(), cmdStr.end());
    cmd.push_back('\0');

    BOOL ok = CreateProcessA(NULL, cmd.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL,
                             dirTrabajo.c_str(), &si, &pi);

    CloseHandle(hStdoutWrite);
    CloseHandle(hStdinRead);

    if (!ok)
    {
        ultimoErrorPython = "CreateProcess fallo (codigo " + to_string(GetLastError()) +
                            "). Comando: " + cmdStr + " | Directorio: " + rutaBase;
        CloseHandle(hStdoutRead);
        CloseHandle(hStdinWrite);
        return nullptr;
    }

    PythonProcess *proc = new PythonProcess;
    proc->hProcess = pi.hProcess;
    proc->hStdinWrite = hStdinWrite;
    proc->hStdoutRead = hStdoutRead;

    CloseHandle(pi.hThread);
    return proc;
}

void escribir(PythonProcess *proc, const string &mensaje)
{
    DWORD written;
    string codificado = "";
    for (char c : mensaje)
    {
        if (c == '\n')
            codificado += "\\n";
        else if (c == '\r')
            continue;
        else
            codificado += c;
    }
    string linea = codificado + "\n";
    WriteFile(proc->hStdinWrite, linea.c_str(), (DWORD)linea.size(), &written, NULL);
}

string leer(PythonProcess *proc)
{
    // Antes: un ReadFile(...,1,...) por CADA byte que mandaba Python (una
    // syscall de Windows por caracter). Con respuestas de varios miles de
    // caracteres eso eran miles de llamadas al sistema por linea. Ahora se
    // lee en bloques de 4KB a un buffer y se va consumiendo caracter a
    // caracter desde memoria; solo se vuelve a llamar ReadFile cuando el
    // buffer se agota.
    static const DWORD TAM_BLOQUE = 4096;
    string linea;

    while (true)
    {
        if (proc->bufferPos >= proc->bufferLectura.size())
        {
            char bloque[TAM_BLOQUE];
            DWORD leidos;
            if (!ReadFile(proc->hStdoutRead, bloque, TAM_BLOQUE, &leidos, NULL))
                return "";
            if (leidos == 0)
                return "";
            proc->bufferLectura.assign(bloque, leidos);
            proc->bufferPos = 0;
        }

        char c = proc->bufferLectura[proc->bufferPos++];
        if (c == '\n')
            break;
        if (c != '\r')
            linea += c;
    }
    return linea;
}

void close_python(PythonProcess *proc)
{
    if (!proc)
        return;
    CloseHandle(proc->hStdinWrite);
    CloseHandle(proc->hStdoutRead);
    WaitForSingleObject(proc->hProcess, INFINITE);
    CloseHandle(proc->hProcess);
    delete proc;
}

// =====================================================================================
// FUENTE PARA EL DIALOGO — la misma que usaba el chat de pizarra: solo los
// codepoints que hacen falta para texto en espanol (acentos, ñ, ¿, ¡).
// =====================================================================================

Font LoadChatFont(const char *path, int baseSize = 64)
{
    vector<int> codepoints;
    for (int c = 32; c <= 126; c++)
        codepoints.push_back(c);
    for (int c = 0x00A0; c <= 0x00FF; c++)
        codepoints.push_back(c);
    for (int c = 0x2010; c <= 0x2027; c++)
        codepoints.push_back(c);
    for (int c = 0x2039; c <= 0x203A; c++)
        codepoints.push_back(c);

    Font f = LoadFontEx(path, baseSize, codepoints.data(), (int)codepoints.size());
    SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
    return f;
}

Font fuenteChat; // se carga en main()

// Envuelve texto en lineas que no superen maxWidth pixeles (se mide con la
// fuente real del dialogo, no con la fuente por defecto de raylib).
vector<string> EnvolverTexto(Font font, const string &texto, int maxWidth, int fontSize)
{
    vector<string> lineas;
    istringstream iss(texto);
    string palabra, actual;
    while (iss >> palabra)
    {
        string prueba = actual.empty() ? palabra : actual + " " + palabra;
        if (MeasureTextEx(font, prueba.c_str(), (float)fontSize, 1.0f).x > maxWidth && !actual.empty())
        {
            lineas.push_back(actual);
            actual = palabra;
        }
        else
        {
            actual = prueba;
        }
    }
    if (!actual.empty())
        lineas.push_back(actual);
    if (lineas.empty())
        lineas.push_back("");
    return lineas;
}

vector<string> EnvolverTextoMultilinea(Font font, const string &texto, int maxWidth, int fontSize)
{
    vector<string> resultado;
    size_t start = 0;
    while (start <= texto.size())
    {
        size_t nl = texto.find('\n', start);
        string linea = (nl == string::npos) ? texto.substr(start) : texto.substr(start, nl - start);
        for (auto &l : EnvolverTexto(font, linea, maxWidth, fontSize))
            resultado.push_back(l);
        if (nl == string::npos)
            break;
        start = nl + 1;
    }
    return resultado;
}

// Divide y envuelve el texto del input del usuario en lineas que caben en el ancho maximo,
// preservando los saltos de linea manuales (\n) y anadiendo el prefijo "> " en la primera linea.
vector<string> ObtenerLineasInput(Font font, const string &texto, int maxWidth, int fontSize)
{
    vector<string> resultado;
    if (texto.empty())
    {
        resultado.push_back("> ");
        return resultado;
    }

    vector<string> rawLines;
    size_t start = 0;
    while (start <= texto.size())
    {
        size_t nl = texto.find('\n', start);
        if (nl == string::npos)
        {
            rawLines.push_back(texto.substr(start));
            break;
        }
        else
        {
            rawLines.push_back(texto.substr(start, nl - start));
            start = nl + 1;
        }
    }

    for (size_t i = 0; i < rawLines.size(); i++)
    {
        string lineaConPrefijo = (i == 0) ? ("> " + rawLines[i]) : rawLines[i];
        if (lineaConPrefijo.empty())
        {
            resultado.push_back("");
        }
        else
        {
            for (auto &l : EnvolverTexto(font, lineaConPrefijo, maxWidth, fontSize))
                resultado.push_back(l);
        }
    }

    if (resultado.empty())
        resultado.push_back("> ");

    return resultado;
}

// Codifica un codepoint Unicode (el que devuelve GetCharPressed) como UTF-8.
void AgregarUTF8(string &destino, int codepoint)
{
    if (codepoint < 0x80)
    {
        destino += (char)codepoint;
    }
    else if (codepoint < 0x800)
    {
        destino += (char)(0xC0 | (codepoint >> 6));
        destino += (char)(0x80 | (codepoint & 0x3F));
    }
    else if (codepoint < 0x10000)
    {
        destino += (char)(0xE0 | (codepoint >> 12));
        destino += (char)(0x80 | ((codepoint >> 6) & 0x3F));
        destino += (char)(0x80 | (codepoint & 0x3F));
    }
    else
    {
        destino += (char)(0xF0 | (codepoint >> 18));
        destino += (char)(0x80 | ((codepoint >> 12) & 0x3F));
        destino += (char)(0x80 | ((codepoint >> 6) & 0x3F));
        destino += (char)(0x80 | (codepoint & 0x3F));
    }
}

// Borra el ultimo caracter UTF-8 completo (puede ocupar varios bytes).
void BorrarUltimoCaracterUTF8(string &texto)
{
    if (texto.empty())
        return;
    size_t i = texto.size() - 1;
    while (i > 0 && ((unsigned char)texto[i] & 0xC0) == 0x80)
        i--;
    texto.erase(i);
}

// =====================================================================================
// HILO LECTOR: leer() bloquea hasta que llega una linea completa, asi que corre
// aparte y deja cada linea en una cola protegida por mutex; el hilo de Raylib la
// revisa una vez por frame para no congelar la ventana mientras la IA responde.
// =====================================================================================

struct LineaIA
{
    string tipo;      // "RESPUESTA", "PIZARRA", "ERROR", "TITULO", "NEXT_CLASS" u "OTRO"
    string contenido; // linea cruda sin el prefijo
};

mutex colaMutex;
queue<LineaIA> colaRespuestas;
atomic<bool> esperandoRespuesta{false};

void hiloLector(PythonProcess *pipe)
{
    while (true)
    {
        string linea = leer(pipe);
        if (linea.empty())
            break; // pipe cerrado (EOF) o error de lectura: fin del hilo

        LineaIA li;
        if (linea.rfind("RESPUESTA:", 0) == 0)
        {
            li.tipo = "RESPUESTA";
            li.contenido = linea.substr(10);
        }
        else if (linea.rfind("PIZARRA:", 0) == 0)
        {
            li.tipo = "PIZARRA";
            li.contenido = linea.substr(8);
        }
        else if (linea.rfind("ERROR:", 0) == 0)
        {
            li.tipo = "ERROR";
            li.contenido = linea.substr(6);
        }
        else if (linea.rfind("TITULO:", 0) == 0)
        {
            li.tipo = "TITULO";
            li.contenido = linea.substr(7);
        }
        else if (linea.rfind("RACHA_CORRECTAS:", 0) == 0)
        {
            li.tipo = "RACHA_CORRECTAS";
            li.contenido = linea.substr(16);
            cout << linea << endl;
        }
        else if (linea == "NEXT_CLASS")
        {
            // Senal de control aparte (ver ia_mind.py): el alumno ya
            // demostro, respondiendo las preguntas de verificacion del
            // profesor, que esta listo para pasar a la siguiente leccion.
            li.tipo = "NEXT_CLASS";
        }
        else
        {
            li.tipo = "OTRO";
            li.contenido = linea;
        }

        lock_guard<mutex> lock(colaMutex);
        colaRespuestas.push(li);
    }
}

// =====================================================================================
// PAGINACION DINAMICA BASADA EN NUMERO DE LINEAS
//
//   Calcula las dimensiones de la caja de dialogo y subdivide el texto en paginas
//   midiendo exactamente cuantas lineas visibles caben en la pantalla segun la fuente,
//   para evitar cualquier desbordamiento visual fuera de la burbuja de dialogo.
// =====================================================================================

float factorEscala();

void ObtenerDimensionesDialogo(int &maxWidth, int &fontSize, int &maxLines)
{
    float scale = factorEscala();
    float VW = GetScreenWidth() / 100.0f;
    float VH = GetScreenHeight() / 100.0f;

    float texW = (Dialogo.width > 0) ? (float)Dialogo.width : 300.0f;
    float texH = (Dialogo.height > 0) ? (float)Dialogo.height : 80.0f;

    Rectangle dialogoRect = {
        2 * VW / 1.87f,
        76 * VH / 1.03f,
        VW * texW / 1.87f,
        VH * texH / 1.03f};

    fontSize = (int)(26 * scale);
    if (fontSize < 14)
        fontSize = 14;

    maxWidth = (int)(dialogoRect.width * 0.88f);
    if (maxWidth < 100)
        maxWidth = 100;

    float availableHeight = dialogoRect.height * 0.61f;
    int lineSpacing = fontSize + 6;

    maxLines = (int)((availableHeight - fontSize) / lineSpacing) + 1;
    if (maxLines < 2)
        maxLines = 2;
}

vector<string> PaginarTextoInteligente(Font font, const string &quien, const string &texto, int maxWidth, int fontSize, int maxLines)
{
    vector<string> paginas;
    if (texto.empty())
    {
        paginas.push_back("");
        return paginas;
    }

    string etiqueta = quien.empty() ? "" : (quien + ": ");

    vector<string> rawLines;
    {
        size_t start = 0;
        while (start <= texto.size())
        {
            size_t nl = texto.find('\n', start);
            if (nl == string::npos)
            {
                rawLines.push_back(texto.substr(start));
                break;
            }
            else
            {
                rawLines.push_back(texto.substr(start, nl - start));
                start = nl + 1;
            }
        }
    }

    string paginaActual = "";

    auto cuentaLineas = [&](const string &cand) -> int
    {
        return (int)EnvolverTextoMultilinea(font, etiqueta + cand, maxWidth, fontSize).size();
    };

    for (size_t lineIdx = 0; lineIdx < rawLines.size(); lineIdx++)
    {
        const string &linea = rawLines[lineIdx];

        vector<string> palabras;
        {
            istringstream iss(linea);
            string p;
            while (iss >> p)
                palabras.push_back(p);
        }

        if (palabras.empty())
        {
            string prueba = paginaActual.empty() ? "" : (paginaActual + "\n");
            int nLineas = cuentaLineas(prueba);
            if (!paginaActual.empty() && nLineas > maxLines)
            {
                paginas.push_back(paginaActual);
                paginaActual = "";
            }
            else
            {
                paginaActual = prueba;
            }
            continue;
        }

        for (size_t wIdx = 0; wIdx < palabras.size(); wIdx++)
        {
            const string &palabra = palabras[wIdx];

            string prueba = paginaActual;
            if (prueba.empty())
            {
                prueba = palabra;
            }
            else if (wIdx == 0)
            {
                if (prueba.back() == '\n')
                    prueba += palabra;
                else
                    prueba += "\n" + palabra;
            }
            else
            {
                if (prueba.back() == '\n')
                    prueba += palabra;
                else
                    prueba += " " + palabra;
            }

            int nLineas = cuentaLineas(prueba);

            if (nLineas <= maxLines)
            {
                paginaActual = prueba;
            }
            else
            {
                if (!paginaActual.empty())
                {
                    paginas.push_back(paginaActual);
                    paginaActual = palabra;
                }
                else
                {
                    paginaActual = palabra;
                }
            }
        }
    }

    if (!paginaActual.empty())
    {
        paginas.push_back(paginaActual);
    }

    if (paginas.empty())
    {
        paginas.push_back("");
    }

    return paginas;
}

struct PaginaDialogo
{
    string quien;
    string texto;
    Color color;
};

void EncolarDialogo(vector<PaginaDialogo> &cola, const string &quien, const string &texto, Color color)
{
    int maxWidth = 0, fontSize = 0, maxLines = 0;
    ObtenerDimensionesDialogo(maxWidth, fontSize, maxLines);
    for (auto &bloque : PaginarTextoInteligente(fuenteChat, quien, texto, maxWidth, fontSize, maxLines))
        cola.push_back({quien, bloque, color});
}

vector<PaginaDialogo> colaDialogo;
int indiceDialogoClase = 0;

// =====================================================================================
// PROGRESO DEL ALUMNO (que leccion del temario le toca)
//
//   Se guarda unicamente el NUMERO de la leccion (indice dentro del arreglo
//   "temas" de clase()) en un archivo de texto plano, en una ruta relativa
//   al ejecutable. Si el archivo no existe o esta corrupto, se asume que el
//   alumno empieza desde la leccion 0.
// =====================================================================================

// =====================================================================================
// PROGRESO DEL ALUMNO (Base de datos simple unificada)
//
// Se guarda el número de lección de todas las aulas en un solo archivo de texto,
// usando el formato: [id_aula] [leccion]. Ej: "principal 5", "niv1 2".
// =====================================================================================

static const char *RUTA_PROGRESO_UNIFICADO = "assets\\bdd\\progreso_global.txt";

void AsegurarCarpetaProgreso()
{
    CreateDirectoryA("assets", NULL);
    CreateDirectoryA("assets\\bdd", NULL);
}

struct InfoChat
{
    int id;
    string titulo;
    vector<pair<string, string>> historial;
};

int idChatActual = 1;
string tituloChatActual = "Clase Personalizada";
vector<pair<string, string>> historialChatActual;

void AsegurarCarpetaChats()
{
    AsegurarCarpetaProgreso();
    CreateDirectoryA("assets\\bdd\\chats", NULL);
}

string RutaChat(int id)
{
    return "assets\\bdd\\chats\\" + to_string(id) + ".txt";
}

vector<InfoChat> CargarListaChats()
{
    AsegurarCarpetaChats();
    vector<InfoChat> lista;
    for (int i = 1; i <= 200; i++)
    {
        string ruta = RutaChat(i);
        ifstream arc(ruta);
        if (!arc.is_open())
        {
            arc.open("BDD\\chats\\" + to_string(i) + ".txt");
        }
        if (!arc.is_open())
            continue;

        InfoChat chat;
        chat.id = i;
        string primeraLinea;
        if (getline(arc, primeraLinea))
        {
            if (!primeraLinea.empty() && primeraLinea.back() == '\r')
                primeraLinea.pop_back();
            chat.titulo = primeraLinea.empty() ? ("Chat #" + to_string(i)) : primeraLinea;
        }
        else
        {
            chat.titulo = "Chat #" + to_string(i);
        }

        string linea;
        while (getline(arc, linea))
        {
            if (!linea.empty() && linea.back() == '\r')
                linea.pop_back();
            if (linea.empty())
                continue;
            size_t pos = linea.find(": ");
            if (pos != string::npos)
            {
                string quien = linea.substr(0, pos);
                string texto = linea.substr(pos + 2);
                chat.historial.push_back({quien, texto});
            }
            else
            {
                chat.historial.push_back({"Profesor", linea});
            }
        }
        arc.close();
        lista.push_back(chat);
    }
    return lista;
}

void GuardarChat(int id, const string &titulo, const vector<pair<string, string>> &historial)
{
    AsegurarCarpetaChats();
    string ruta = RutaChat(id);
    ofstream arc(ruta, ios::trunc);
    if (!arc.is_open())
        return;
    arc << titulo << "\n";
    for (auto &h : historial)
    {
        string plano = h.second;
        for (char &c : plano)
            if (c == '\n')
                c = ' ';
        arc << h.first << ": " << plano << "\n";
    }
    arc.close();
}

int ObtenerSiguienteIdChat()
{
    vector<InfoChat> lista = CargarListaChats();
    int maxId = 0;
    for (auto &c : lista)
        if (c.id > maxId)
            maxId = c.id;
    return maxId + 1;
}

// Lee todo el archivo y lo carga en un mapa (diccionario)
map<string, int> LeerTodoElProgreso()
{
    map<string, int> datos;
    ifstream archivo(RUTA_PROGRESO_UNIFICADO);
    if (archivo.is_open())
    {
        string id;
        int leccion;
        while (archivo >> id >> leccion)
        {
            datos[id] = leccion;
        }
    }
    return datos;
}

// Devuelve el progreso de un aula específica
int CargarProgreso(const string &idAula)
{
    map<string, int> datos = LeerTodoElProgreso();
    if (datos.find(idAula) != datos.end())
        return datos[idAula];
    return 0; // Si no existe, empieza en la lección 0
}

// Sobrescribe el archivo completo actualizando solo el aula que cambió
void GuardarProgreso(const string &idAula, int leccion)
{
    AsegurarCarpetaProgreso();
    map<string, int> datos = LeerTodoElProgreso();
    datos[idAula] = leccion;

    ofstream archivo(RUTA_PROGRESO_UNIFICADO, ios::trunc);
    if (archivo.is_open())
    {
        for (auto const &[id, lec] : datos)
        {
            archivo << id << " " << lec << "\n";
        }
    }
    else
    {
        EncolarDialogo(colaDialogo, "Sistema", "No se pudo guardar el progreso.", RED);
    }
}

// =====================================================================================
// CONOCIMIENTO PREVIO DEL ALUMNO (para que la IA no asuma algo que no ha visto)
//
//   Cada vez que se termina una leccion (de cualquier temario: principal o
//   de una aula de nivel), se anota el tema en un archivo de texto plano,
//   uno por linea, sin duplicados. Python (ia_mind.py) lee este mismo
//   archivo con una ruta relativa (../assets/bdd/conocimiento.txt) y lo
//   agrega como contexto al prompt de sistema, para no explicar ni asumir
//   nada que el alumno todavia no ha visto en el juego.
// =====================================================================================

static const char *RUTA_CONOCIMIENTO = "assets\\bdd\\conocimiento.txt";

void RegistrarConocimientoAprendido(const string &tema)
{
    if (tema.empty())
        return;

    // Evita duplicar la misma linea si el alumno vuelve a pasar por la
    // misma leccion (por ejemplo, si ya termino todo un temario y se
    // queda en la ultima leccion entrando y saliendo varias veces).
    {
        ifstream lectura(RUTA_CONOCIMIENTO);
        if (lectura.is_open())
        {
            string linea;
            while (getline(lectura, linea))
                if (linea == tema)
                    return;
        }
    }

    AsegurarCarpetaProgreso();
    ofstream archivo(RUTA_CONOCIMIENTO, ios::app);
    if (!archivo.is_open())
        return;

    string plano = tema;
    for (char &c : plano)
        if (c == '\n')
            c = ' ';

    archivo << plano << "\n";
}

// =====================================================================================
// HISTORIAL DE PREGUNTAS/RESPUESTAS (analitica basica)
//
//   Cada linea del alumno y cada respuesta del profesor se anota, con fecha/hora
//   y numero de leccion, en un archivo de texto plano de solo-anexado. Sirve para
//   revisar despues en que leccion se atoran mas los alumnos o que dudas repiten,
//   sin necesitar una base de datos. No afecta el flujo del juego si falla.
// =====================================================================================

static const char *RUTA_HISTORIAL = "assets\\bdd\\historial.log";

void RegistrarHistorial(int leccion, const string &quien, const string &texto)
{
    AsegurarCarpetaProgreso();
    ofstream archivo(RUTA_HISTORIAL, ios::app);
    if (!archivo.is_open())
        return;

    time_t ahora = time(nullptr);
    tm *lt = localtime(&ahora);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", lt);

    // Una entrada = una linea: los saltos de linea del texto se aplanan.
    string plano = texto;
    for (char &c : plano)
        if (c == '\n')
            c = ' ';

    archivo << "[" << buf << "] leccion=" << leccion << " " << quien << ": " << plano << "\n";
}

// ---- Estado de la sesion de IA de la escena "clase" (global: persiste aunque
//      el alumno entre y salga de la escena varias veces con ESC) ----
PythonProcess *pipeClase = nullptr;
thread hiloClase;
bool claseConectada = false;
bool claseIniciada = false; // evita relanzar Python cada vez que se re-entra a "clase"
string entradaUsuarioClase;
Texture2D texturaFormula = {0};
bool hayFormula = false;
int leccionActual = 0;                 // indice del arreglo "temas" (clase()) en el que esta el alumno
bool primeraRespuestaPendiente = true; // true hasta que llegue la primera respuesta (la explicacion de la leccion)
bool nivelListoParaAvanzar = false;    // true cuando el profesor (IA) ya mando la senal NEXT_CLASS para esta leccion

// =====================================================================================
// REINICIAR TODA LA INFORMACION DEL USUARIO DE LAS BASES DE DATOS Y ESTADO
// =====================================================================================
void BorrarTodaLaInformacionUsuario()
{
    std::error_code ec;

    // 1. Borrar archivo unificado de progreso global
    std::filesystem::remove(RUTA_PROGRESO_UNIFICADO, ec);
    std::filesystem::remove("assets/bdd/progreso_global.txt", ec);

    // 2. Borrar base de datos de conocimiento adquirido (para contexto de IA)
    std::filesystem::remove(RUTA_CONOCIMIENTO, ec);
    std::filesystem::remove("assets/bdd/conocimiento.txt", ec);

    // 3. Borrar historial de analiticas y preguntas/respuestas
    std::filesystem::remove(RUTA_HISTORIAL, ec);
    std::filesystem::remove("assets/bdd/historial.log", ec);

    // 4. Borrar logs de errores de IA
    std::filesystem::remove("assets\\bdd\\error_ia.log", ec);
    std::filesystem::remove("assets/bdd/error_ia.log", ec);

    // 5. Borrar todos los chats personalizados guardados
    auto borrarArchivosDeCarpeta = [&](const string &rutaDir)
    {
        if (std::filesystem::exists(rutaDir, ec))
        {
            for (const auto &entry : std::filesystem::directory_iterator(rutaDir, ec))
            {
                if (entry.is_regular_file(ec))
                {
                    std::filesystem::remove(entry.path(), ec);
                }
            }
        }
    };

    borrarArchivosDeCarpeta("assets\\bdd\\chats");
    borrarArchivosDeCarpeta("assets/bdd/chats");
    borrarArchivosDeCarpeta("BDD\\chats");
    borrarArchivosDeCarpeta("BDD/chats");

    // 6. Borrar imagenes generadas de la pizarra de IA si existen
    borrarArchivosDeCarpeta("IA\\pizarra");
    borrarArchivosDeCarpeta("IA/pizarra");

    // 7. Borrar archivos de progreso legados si estuvieran presentes
    std::filesystem::remove("progress.txt", ec);
    for (int i = 1; i <= 8; i++)
    {
        std::filesystem::remove("progress_niv" + to_string(i) + ".txt", ec);
        std::filesystem::remove("assets\\bdd\\progress_niv" + to_string(i) + ".txt", ec);
        std::filesystem::remove("assets/bdd/progress_niv" + to_string(i) + ".txt", ec);
    }

    // 8. Asegurar que las carpetas base queden creadas y limpias
    AsegurarCarpetaProgreso();
    AsegurarCarpetaChats();

    // 9. Reiniciar variables globales y estado en memoria
    idChatActual = 1;
    tituloChatActual = "Clase Personalizada";
    historialChatActual.clear();

    leccionActual = 0;
    claseIniciada = false;
    primeraRespuestaPendiente = true;
    nivelListoParaAvanzar = false;
    entradaUsuarioClase = "";
    hayFormula = false;

    GX1 = 99999999;
    GY1 = 99999999;
    GX2 = 99999999;
    GY2 = 99999999;
    GXH2 = 99999999;
    GYH2 = 99999999;
    for (int i = 0; i < 8; i++)
    {
        GXAula[i] = 99999999.0f;
        GYAula[i] = 99999999.0f;
    }
}

// ============================================================
//  TRANSICION DE ESCENA (fundido a negro y de vuelta)
// ============================================================
// Al usar un "Exit", en vez de cambiar de escena al instante, la pantalla
// se va oscureciendo sobre la escena ACTUAL (fade-out). Cuando llega a
// negro total, recien ahi se cambia "page" de verdad, y la escena NUEVA
// arranca completamente negra y se va aclarando (fade-in).
enum FadeState
{
    FADE_NONE,
    FADE_OUT,
    FADE_IN
};
FadeState fadeState = FADE_IN; // la primera escena tambien aparece con fade-in
int fadeAlpha = 255;           // 0 = escena totalmente visible, 255 = pantalla totalmente negra
const int FADE_SPEED = 8;      // cuanto sube/baja fadeAlpha por frame (255/8 ≈ 32 frames ≈ 0.53s a 60 FPS)
string nextPage = "";          // a que "page" saltar cuando el fade-out termine de oscurecer

// Actualiza fadeAlpha/fadeState un frame. Si el fade-out acaba de completarse
// (pantalla ya totalmente negra), cambia "page" y devuelve true para que la
// funcion de la escena actual haga "return true;" de inmediato.
bool actualizarFade()
{
    if (fadeState == FADE_IN)
    {
        fadeAlpha -= FADE_SPEED;
        if (fadeAlpha <= 0)
        {
            fadeAlpha = 0;
            fadeState = FADE_NONE;
        }
    }
    else if (fadeState == FADE_OUT)
    {
        fadeAlpha += FADE_SPEED;
        if (fadeAlpha >= 255)
        {
            fadeAlpha = 255;
            page = nextPage;
            fadeState = FADE_IN; // la escena que viene entra revelandose desde negro
            return true;
        }
    }
    return false;
}

// Dibuja el velo negro semitransparente encima de todo lo demas.
void dibujarFade()
{
    if (fadeAlpha > 0)
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, (unsigned char)fadeAlpha});
}

// ============================================================
//  MENSAJES INTERACTIVOS (HUD PROMPTS)
// ============================================================
// Dibuja un aviso interactivo flotante en la parte inferior central de la pantalla
// con una suave animacion de flotacion y diseno translucido.
void DibujarPromptInteractivo(const string &tecla, const string &accion)
{
    float scale = factorEscala();
    int fontSize = (int)(22 * scale);
    if (fontSize < 14)
        fontSize = 14;

    string txtBadge = "[" + tecla + "]";
    string txtAccion = " Presiona " + txtBadge + " " + accion;

    Vector2 tamTexto = MeasureTextEx(fuenteChat, txtAccion.c_str(), (float)fontSize, 1.0f);

    float padX = 22 * scale;
    float padY = 12 * scale;
    float boxW = tamTexto.x + padX * 2.0f;
    float boxH = tamTexto.y + padY * 2.0f;

    float screenW = (float)GetScreenWidth();
    float screenH = (float)GetScreenHeight();

    float posX = (screenW - boxW) / 2.0f;
    float posY = screenH - boxH - (45 * scale);

    // Animacion suave de levitacion senoidal
    float time = (float)GetTime();
    float floatOffset = sinf(time * 5.0f) * (4.0f * scale);
    posY += floatOffset;

    Rectangle box = {posX, posY, boxW, boxH};

    // Fondo translucido elegante
    DrawRectangleRounded(box, 0.4f, 8, Color{15, 20, 32, 220});
    // Borde brillante dorado
    DrawRectangleRoundedLines(box, 0.4f, 8, Color{255, 200, 60, 240});

    // Dibujar texto con resaltado de la tecla
    Vector2 textPos = {posX + padX, posY + padY};

    string prefix = " Presiona ";
    Vector2 tamPrefix = MeasureTextEx(fuenteChat, prefix.c_str(), (float)fontSize, 1.0f);
    DrawTextEx(fuenteChat, prefix.c_str(), textPos, (float)fontSize, 1.0f, WHITE);

    Vector2 posBadge = {textPos.x + tamPrefix.x, textPos.y};
    Vector2 tamBadge = MeasureTextEx(fuenteChat, txtBadge.c_str(), (float)fontSize, 1.0f);
    DrawTextEx(fuenteChat, txtBadge.c_str(), posBadge, (float)fontSize, 1.0f, Color{255, 220, 80, 255});

    string suffix = " " + accion;
    Vector2 posSuffix = {posBadge.x + tamBadge.x, textPos.y};
    DrawTextEx(fuenteChat, suffix.c_str(), posSuffix, (float)fontSize, 1.0f, WHITE);
}

// Dibuja un aviso discreto de salida/controles en la esquina superior derecha
void DibujarPromptEsquina(const string &tecla, const string &accion)
{
    float scale = factorEscala();
    int fontSize = (int)(18 * scale);
    if (fontSize < 12)
        fontSize = 12;

    string txtBadge = "[" + tecla + "]";
    string txtCompleto = "Presiona " + txtBadge + " " + accion;

    Vector2 tamTexto = MeasureTextEx(fuenteChat, txtCompleto.c_str(), (float)fontSize, 1.0f);

    float padX = 14 * scale;
    float padY = 8 * scale;
    float boxW = tamTexto.x + padX * 2.0f;
    float boxH = tamTexto.y + padY * 2.0f;

    float screenW = (float)GetScreenWidth();

    float posX = screenW - boxW - (20 * scale);
    float posY = 20 * scale;

    Rectangle box = {posX, posY, boxW, boxH};

    DrawRectangleRounded(box, 0.35f, 6, Color{10, 14, 24, 200});
    DrawRectangleRoundedLines(box, 0.35f, 6, Color{180, 190, 210, 180});

    Vector2 textPos = {posX + padX, posY + padY};

    string prefix = "Presiona ";
    Vector2 tamPrefix = MeasureTextEx(fuenteChat, prefix.c_str(), (float)fontSize, 1.0f);
    DrawTextEx(fuenteChat, prefix.c_str(), textPos, (float)fontSize, 1.0f, LIGHTGRAY);

    Vector2 posBadge = {textPos.x + tamPrefix.x, textPos.y};
    Vector2 tamBadge = MeasureTextEx(fuenteChat, txtBadge.c_str(), (float)fontSize, 1.0f);
    DrawTextEx(fuenteChat, txtBadge.c_str(), posBadge, (float)fontSize, 1.0f, Color{255, 215, 0, 255});

    string suffix = " " + accion;
    Vector2 posSuffix = {posBadge.x + tamBadge.x, textPos.y};
    DrawTextEx(fuenteChat, suffix.c_str(), posSuffix, (float)fontSize, 1.0f, LIGHTGRAY);
}

// Devuelve el arreglo de 4 texturas correspondiente a una direccion.
Texture2D *dirArray(char dir)
{
    switch (dir)
    {
    case 'W':
        return playerW;
    case 'A':
        return playerA;
    case 'D':
        return playerD;
    default:
        return playerS; // 'S' y cualquier otro caso
    }
}

// ============================================================
//  SISTEMA DE ESCALADO RESPONSIVE
// ============================================================
// Resolucion "de diseno": la resolucion con la que se construyeron
// originalmente los rectangulos de colision, el tamano del jugador
// y la escala del mapa (5x el PNG original).
const float REF_WIDTH = 1600.0f;
const float REF_HEIGHT = 900.0f;

// "Unidad de medida" de referencia: 1% del promedio (ancho+alto).
// A esta resolucion, factorEscala() = 1.0, y el juego se comporta
// EXACTAMENTE igual que el codigo original.
const float REF_UNIT = (REF_WIDTH + REF_HEIGHT) / 200.0f; // 12.5

// Tamanos "base" (unidades de diseno), se multiplican por el factor
// de escala cada frame.
const float PLAYER_SIZE_BASE = 45.0f;
const float MOVE_SPEED_BASE = 15.0f;

// Desplazamiento de la hitbox RESPECTO AL SPRITE del jugador (unidades de
// diseno, se escalan con "scale" igual que todo lo demas). El sprite
// siempre se dibuja centrado en pantalla (fijo); este offset solo mueve
// la hitbox de colisiones. Positivo en X mueve la hitbox a la DERECHA del
// sprite, negativo a la IZQUIERDA. Positivo en Y la mueve hacia ABAJO del
// sprite, negativo hacia ARRIBA.
const float HITBOX_OFFSET_X_BASE = 0.0f;
const float HITBOX_OFFSET_Y_BASE = 75.0f;
const float MAP_SCALE_BASE = 5.0f; // el mapa ya es 5x el PNG original

// Tamano real del sprite del profe, en pixeles del PNG original.
const float PROFE_W_PX = 25.0f;
const float PROFE_H_PX = 33.0f;

// Posicion del profe en el mismo "espacio local del mapa" que col[]
// (fija: es la misma logica que (x+300)*scale al dibujarlo, solo que
// aqui separamos el offset "300,970" en constantes con nombre).
const float PROFE_LOCAL_X = 300.0f;
const float PROFE_LOCAL_Y = 970.0f;

// Unidad de medida actual: 1% del promedio ancho+alto de la ventana,
// igual que un "vw/vh" de HTML pero combinando ambos ejes.
float unidadActual()
{
    return (GetScreenWidth() + GetScreenHeight()) / 200.0f;
}

// Factor de escala relativo a la resolucion de diseno.
// Es UN SOLO numero (no un x/y independiente), por eso el mapa
// crece o se achica de forma uniforme y nunca se deforma.
float factorEscala()
{
    return unidadActual() / REF_UNIT;
}

// ============================================================
//  SISTEMA DE MINIMAPA (Esquina Superior Derecha, Escala 0.5x del PNG original)
// ============================================================
void DibujarMinimapa(Texture2D mainMap, float x, float y, float scale,
                     Texture2D bgMap = {0}, float bgOffsetX = 0.0f, float bgOffsetY = 0.0f,
                     float profeLocalX = -1.0f, float profeLocalY = -1.0f)
{
    if (mainMap.id == 0)
        return;

    // Tamano del cuadro del minimapa y margen superior derecho
    float mmSize = 160.0f * scale;
    if (mmSize < 100.0f)
        mmSize = 100.0f;
    float margin = 20.0f * scale;

    float screenW = (float)GetScreenWidth();
    float mmX = screenW - mmSize - margin;
    float mmY = margin;

    float mmCenterX = mmX + mmSize / 2.0f;
    float mmCenterY = mmY + mmSize / 2.0f;

    // Posicion del personaje en el mapa (en unidades de diseno)
    float playerMapX = (screenW / 2.0f) / scale - x;
    float playerMapY = ((float)GetScreenHeight() / 2.0f) / scale - y;

    // Posicion del personaje en pixeles del PNG original
    float playerPngX = playerMapX / MAP_SCALE_BASE;
    float playerPngY = playerMapY / MAP_SCALE_BASE;

    // Escala del PNG dentro del minimapa: exactamente 0.5 del PNG original (escalado con la ventana)
    float miniScale = 0.5f * scale;

    // Esquina superior izquierda del PNG dibujado para que el jugador quede centrado
    float miniTexX = mmCenterX - playerPngX * miniScale;
    float miniTexY = mmCenterY - playerPngY * miniScale;

    // Recortar la renderizacion estrictamente al area del minimapa
    BeginScissorMode((int)mmX, (int)mmY, (int)mmSize, (int)mmSize);

    // Fondo translucido del minimapa
    DrawRectangle((int)mmX, (int)mmY, (int)mmSize, (int)mmSize, Color{15, 20, 32, 230});

    // Dibujar mapa secundario si aplica (ej. mapa_piso1 en info)
    if (bgMap.id != 0)
    {
        float miniBgX = miniTexX + (bgOffsetX / MAP_SCALE_BASE) * miniScale;
        float miniBgY = miniTexY + (bgOffsetY / MAP_SCALE_BASE) * miniScale;
        DrawTextureEx(bgMap, {miniBgX, miniBgY}, 0.0f, miniScale, WHITE);
    }

    // Dibujar el PNG del mapa
    DrawTextureEx(mainMap, {miniTexX, miniTexY}, 0.0f, miniScale, WHITE);

    // Indicador del profesor si existe en el mapa
    if (profeLocalX >= 0.0f && profeLocalY >= 0.0f)
    {
        float profePngX = (profeLocalX + (PROFE_W_PX * MAP_SCALE_BASE) / 2.0f) / MAP_SCALE_BASE;
        float profePngY = (profeLocalY + (PROFE_H_PX * MAP_SCALE_BASE) / 2.0f) / MAP_SCALE_BASE;
        float pX = miniTexX + profePngX * miniScale;
        float pY = miniTexY + profePngY * miniScale;
        DrawCircle((int)pX, (int)pY, 4.0f * scale, Color{255, 215, 0, 255});
        DrawCircleLines((int)pX, (int)pY, 4.5f * scale, BLACK);
    }

    // Indicador del personaje (siempre centrado en el minimapa)
    float r = 5.0f * scale;
    DrawCircle((int)mmCenterX, (int)mmCenterY, r, Color{240, 50, 60, 255});
    DrawCircle((int)mmCenterX, (int)mmCenterY, 2.0f * scale, WHITE);
    DrawCircleLines((int)mmCenterX, (int)mmCenterY, r + 0.5f, BLACK);

    // Pequeño indicador de orientacion (W/A/S/D)
    Vector2 tip = {mmCenterX, mmCenterY};
    float tipDist = 8.0f * scale;
    if (lastDir == 'W')
        tip.y -= tipDist;
    else if (lastDir == 'S')
        tip.y += tipDist;
    else if (lastDir == 'A')
        tip.x -= tipDist;
    else if (lastDir == 'D')
        tip.x += tipDist;
    DrawLineEx({mmCenterX, mmCenterY}, tip, 2.0f * scale, Color{240, 50, 60, 255});

    EndScissorMode();

    // Marco exterior con bordes redondeados
    Rectangle mmRec = {mmX, mmY, mmSize, mmSize};
    DrawRectangleRoundedLines(mmRec, 0.1f, 8, Color{255, 200, 60, 220});

    // Insignia superior "MAPA"
    float tagW = 50.0f * scale;
    float tagH = 14.0f * scale;
    float tagX = mmX + (mmSize - tagW) / 2.0f;
    float tagY = mmY - tagH / 2.0f;
    Rectangle tagRec = {tagX, tagY, tagW, tagH};
    DrawRectangleRounded(tagRec, 0.5f, 4, Color{15, 20, 32, 240});
    DrawRectangleRoundedLines(tagRec, 0.5f, 4, Color{255, 200, 60, 200});

    if (fuenteChat.texture.id != 0)
    {
        Vector2 tagTextSize = MeasureTextEx(fuenteChat, "MAPA", 9.0f * scale, 1.0f);
        DrawTextEx(fuenteChat, "MAPA", {tagX + (tagW - tagTextSize.x) / 2.0f, tagY + (tagH - tagTextSize.y) / 2.0f}, 9.0f * scale, 1.0f, Color{255, 220, 100, 255});
    }
}

// Revisa si "player" (en espacio de PANTALLA, ya escalado) choca
// contra alguno de los rectangulos de colision del mapa.
// col[] esta en "unidades de diseno" (sin escalar); mapX/mapY son el
// offset del mapa tambien en unidades de diseno. Se escalan aqui mismo.
bool colisionEnPosicion(Rectangle *col, int n, float mapX, float mapY, float scale, Rectangle player)
{
    for (int i = 0; i < n; i++)
    {
        Rectangle r = {
            (col[i].x + mapX) * scale,
            (col[i].y + mapY) * scale,
            col[i].width * scale,
            col[i].height * scale};
        if (CheckCollisionRecs(player, r))
            return true;
    }
    return false;
}

// Punto de aparicion, en coordenadas del MUNDO (unidades de diseno),
// que siempre debe quedar centrado en pantalla sin importar el
// ancho/alto/aspect-ratio de la ventana. Equivale al x=-1890,y=-1650
// originales, pero expresado como un punto fijo del mapa en vez de
// un offset pensado unicamente para 1600x900.
const float WORLD_SPAWN_X_INFO = 2690.0f;
const float WORLD_SPAWN_Y_INFO = 2000.0f;
const float WORLD_SPAWN_X_H1 = 2505.0f;
const float WORLD_SPAWN_Y_H1 = 4730.0f;

// ============================================================
//  DATOS DE home2 Y LAS 8 AULAS -- TODO: coordenadas reales
// ============================================================
// Todo lo de aqui abajo son PLACEHOLDERS a proposito: valores que
// compilan y corren (para poder probar el flujo completo: escaleras,
// entrar/salir de cada aula, hablar con el profesor, temario de esa
// aula) pero que casi seguro NO calzan con los mapas reales todavia.
// Ajusta cada arreglo con los valores reales de tus PNG (incluido en
// el archivo original, en comentarios como
// "col[i] = {x, y, w, h};" o "Exit = {x, y, w, h};" para home1/info).

// ---- Punto de aparicion al entrar a home2 (analogo a WORLD_SPAWN_X_H1) ----
const float WORLD_SPAWN_X_H2 = 6345.0f; // TODO
const float WORLD_SPAWN_Y_H2 = 600.0f;  // TODO

// ---- Escaleras: un solo rectangulo en home1 (sube) y otro en home2 (baja) ----
Rectangle To_Home2 = {1820, 0, 1410, 215};   // TODO: coordenadas reales en home1
Rectangle To_Home1 = {4820, 465, 1885, 245}; // TODO: coordenadas reales en home2

// ---- Colisiones de home2 (placeholder: un solo borde de ejemplo) ----
vector<Rectangle> COL_HOME2 = {
    {4820, 435, 1885, 55},
    {6705, 465, 175, 11085},
    {2465, 11550, 4415, 130},
    {2465, 2245, 170, 9305},
    {2635, 2140, 2185, 520},
    {4645, 435, 175, 1705},
    {4820, 680, 1010, 130},
    {5840, 645, 35, 2075},
    {4820, 2605, 1010, 55}};

// ---- Las 8 puertas de entrada a cada aula, dentro de home2 ----
// Indice 0 = Niv_1 ... indice 7 = Niv_8.
Rectangle ENTRADA_AULA[8] = {
    {3985, 2660, 290, 85},
    {2635, 3130, 55, 160},
    {2635, 8065, 55, 160},
    {2635, 9320, 55, 160},
    {3095, 11465, 290, 85},
    {4600, 11465, 290, 85},
    {6650, 11035, 55, 160},
    {6650, 6160, 55, 160}};

// ---- Datos por aula (Niv_1..Niv_8), todo placeholder ----
// Punto de aparicion al entrar a cada aula (analogo a WORLD_SPAWN_X_H1).
float WORLD_SPAWN_X_AULA[8] = {2705, 2390, 2320, 2390, 2445, 795, 255, 255}; // TODO
float WORLD_SPAWN_Y_AULA[8] = {1985, 1080, 2870, 1080, 605, 605, 2685, 955}; // TODO

// Rectangulo de salida de vuelta a home2, dentro de cada aula.
Rectangle EXIT_AULA[8] = {
    {2545, 2050, 290, 85},
    {2430, 995, 55, 160},
    {2430, 2785, 55, 160},
    {2430, 955, 55, 160},
    {2300, 515, 290, 85},
    {660, 515, 290, 85},
    {175, 2615, 55, 160},
    {175, 880, 55, 160}};

// Posicion del profesor dentro de cada aula (mismo concepto que
// PROFE_LOCAL_X/Y de info(), pero uno por aula).
float PROFE_LOCAL_X_AULA[8] = {385, 1330, 1330, 1330, 2835, 2835, 1300, 1300}; // TODO
float PROFE_LOCAL_Y_AULA[8] = {1235, 755, 755, 755, 1310, 1310, 2930, 2930};   // TODO

// Colisiones de cada aula (placeholder: un solo borde de ejemplo cada una,
// para que la aula no quede completamente sin paredes mientras se ajustan
// las reales).
vector<Rectangle> COL_AULA[8] = {
    {{3205, 0, 175, 2660},
     {0, 0, 3205, 515},
     {0, 515, 175, 2145},
     {175, 2135, 3030, 525},
     {285, 745, 335, 400},
     {895, 620, 2150, 160},
     {895, 980, 2150, 160},
     {895, 1340, 2150, 160},
     {895, 1700, 2150, 160},
     {385, 1235, 125, 165}}, // TODO: Niv_1
    {{2485, 0, 175, 3650},
     {0, 0, 2485, 515},
     {0, 515, 175, 3135},
     {175, 3135, 2310, 515},
     {635, 635, 400, 335},
     {800, 1115, 160, 2150},
     {1160, 1115, 160, 2150},
     {1520, 1115, 160, 2150},
     {1880, 1115, 160, 2150},
     {1330, 755, 125, 165}}, // TODO: Niv_2
    {{2485, 0, 175, 3650},
     {0, 0, 2485, 515},
     {0, 515, 175, 3135},
     {175, 3135, 2310, 515},
     {635, 635, 400, 335},
     {800, 1115, 160, 2150},
     {1160, 1115, 160, 2150},
     {1520, 1115, 160, 2150},
     {1880, 1115, 160, 2150},
     {1330, 755, 125, 165}}, // TODO: Niv_3
    {{2485, 0, 175, 3650},
     {0, 0, 2485, 515},
     {0, 515, 175, 3135},
     {175, 3135, 2310, 515},
     {635, 635, 400, 335},
     {800, 1115, 160, 2150},
     {1160, 1115, 160, 2150},
     {1520, 1115, 160, 2150},
     {1880, 1115, 160, 2150},
     {1330, 755, 125, 165}}, // TODO: Niv_4
    {{3205, 0, 175, 2660},
     {0, 0, 3205, 515},
     {0, 515, 175, 2145},
     {175, 2135, 3030, 525},
     {2755, 1630, 335, 400},
     {335, 815, 2150, 160},
     {335, 1175, 2150, 160},
     {335, 1535, 2150, 160},
     {335, 1895, 2150, 160},
     {2835, 1310, 125, 165}}, // TODO: Niv_5
    {{3205, 0, 175, 2660},
     {0, 0, 3205, 515},
     {0, 515, 175, 2145},
     {175, 2135, 3030, 525},
     {2755, 1630, 335, 400},
     {335, 815, 2150, 160},
     {335, 1175, 2150, 160},
     {335, 1535, 2150, 160},
     {335, 1895, 2150, 160},
     {2835, 1310, 125, 165}}, // TODO: Niv_6
    {{620, 585, 160, 2150},
     {980, 585, 160, 2150},
     {1340, 585, 160, 2150},
     {1700, 585, 160, 2150},
     {1615, 2880, 400, 255},
     {2485, 0, 175, 3650},
     {0, 0, 2485, 515},
     {0, 515, 175, 3135},
     {175, 3135, 2310, 515},
     {1300, 2930, 125, 165}}, // TODO: Niv_7
    {{620, 585, 160, 2150},
     {980, 585, 160, 2150},
     {1340, 585, 160, 2150},
     {1700, 585, 160, 2150},
     {1615, 2880, 400, 255},
     {2485, 0, 175, 3650},
     {0, 0, 2485, 515},
     {0, 515, 175, 3135},
     {175, 3135, 2310, 515},
     {1300, 2930, 125, 165}} // TODO: Niv_8
};

// ============================================================
//  TEMARIOS DE MATEMATICAS -- Niv_1 .. Niv_8
// ============================================================
// Mismo formato que "temas" (el temario principal, dentro de clase()):
// cada elemento es el prompt que se le manda a la IA para esa leccion,
// y su indice es el "numero de leccion" que se guarda en
// assets/bdd/progress_nivN.txt.
static const vector<string> TemasNiv1 = {
    "Como se eleva un numero a una potencia, con ejemplos como 2 al cuadrado y 3 al cubo. Dame un ejemplo breve de cada uno.",
    "Como se multiplican potencias de la misma base sumando los exponentes. Muestrame un ejemplo corto.",
    "Como se dividen potencias de la misma base restando los exponentes. Dame un ejemplo breve.",
    "Que significa elevar una potencia a otra potencia, multiplicando los exponentes. Muestrame un ejemplo corto.",
    "Que es el exponente cero y por que cualquier numero elevado a cero da 1. Dame un ejemplo breve.",
    "Que es un exponente negativo y como se convierte en una fraccion. Dame un ejemplo corto.",
    "Que es la raiz cuadrada de un numero y como se relaciona con elevar al cuadrado. Muestrame un ejemplo breve.",
    "Como se calculan raices cuadradas exactas de numeros como 36, 49 o 64. Dame un ejemplo corto.",
    "Que es el factorial de un numero y como se calcula (3!, 4!, 5!). Muestrame un ejemplo breve."};

static const vector<string> TemasNiv2 = {
    "Que es una variable en algebra (una letra representa un numero). Dame un ejemplo breve.",
    "Como sustituir una variable por un valor en una expresion que tiene suma y resta. Muestrame un ejemplo corto.",
    "Como sustituir una variable por un valor en una expresion que tiene multiplicacion. Dame un ejemplo breve.",
    "Que es un termino algebraico y cuales son sus partes (coeficiente y variable). Dame un ejemplo corto.",
    "Como reconocer terminos semejantes en una expresion algebraica. Muestrame un ejemplo breve.",
    "Como sumar terminos semejantes. Dame un ejemplo corto.",
    "Como restar terminos semejantes. Muestrame un ejemplo breve.",
    "Que es un monomio y como se identifica su coeficiente y su variable. Dame un ejemplo corto.",
    "Como multiplicar un monomio por un numero, por ejemplo 3 por 2x. Muestrame un ejemplo breve.",
    "Como dividir un monomio entre un numero, por ejemplo 6x entre 2. Dame un ejemplo corto.",
    "Que es un polinomio (varios terminos algebraicos juntos). Muestrame un ejemplo breve.",
    "Como sumar dos polinomios. Dame un ejemplo corto.",
    "Como restar dos polinomios. Muestrame un ejemplo breve.",
    "Como sustituir un valor numerico en un polinomio completo y calcular el resultado. Dame un ejemplo corto."};

static const vector<string> TemasNiv3 = {
    "Que significa una variable elevada a un exponente, como x al cuadrado o x al cubo, y como se relaciona con multiplicarla por si misma. Dame un ejemplo breve.",
    "Como multiplicar variables con exponentes de la misma base, sumando los exponentes. Muestrame un ejemplo corto.",
    "Como dividir variables con exponentes de la misma base, restando los exponentes. Dame un ejemplo breve.",
    "Como multiplicar dos monomios entre si, usando lo que ya vi de exponentes, por ejemplo 2x por 3x. Muestrame un ejemplo corto.",
    "Como dividir un monomio entre otro monomio, por ejemplo 6x al cuadrado entre 2x. Dame un ejemplo breve.",
    "Que es el grado de un monomio y de un polinomio, ahora que ya conozco los exponentes. Muestrame un ejemplo corto.",
    "Que es una ecuacion y en que se diferencia de una expresion algebraica. Dame un ejemplo breve.",
    "Como resolver una ecuacion simple del tipo x + a = b. Muestrame un ejemplo corto.",
    "Como resolver una ecuacion simple del tipo x - a = b. Dame un ejemplo breve.",
    "Como resolver una ecuacion simple del tipo ax = b. Muestrame un ejemplo corto.",
    "Como resolver una ecuacion simple del tipo x/a = b. Dame un ejemplo breve."};

static const vector<string> TemasNiv4 = {
    "Como resolver una ecuacion que combina dos pasos, del tipo Ax + B = C, incluyendo casos donde B es negativo. Muestrame un ejemplo breve de cada caso.",
    "Como resolver una ecuacion cuando la variable aparece en ambos lados. Dame un ejemplo corto.",
    "Como resolver una ecuacion que tiene parentesis, usando la propiedad distributiva. Muestrame un ejemplo breve.",
    "Como comprobar que la solucion de una ecuacion es correcta, sustituyendola de nuevo en la ecuacion original. Dame un ejemplo corto.",
    "Como se desarrolla el cuadrado de un binomio (a+b) al cuadrado, usando la multiplicacion de binomios, y por que da tres terminos. Muestrame un ejemplo breve.",
    "Como se desarrolla el cuadrado de un binomio (a-b) al cuadrado. Dame un ejemplo corto.",
    "Como se desarrolla el producto de binomios conjugados (a+b)(a-b). Muestrame un ejemplo breve.",
    "Como reconocer cual producto notable conviene usar segun la forma del binomio, comparando los tres casos que ya vi. Dame un ejemplo corto de cada uno."};

static const vector<string> TemasNiv5 = {
    "Que significa que un numero sea raiz de un polinomio, es decir, el valor que hace que el polinomio de cero. Dame un ejemplo breve.",
    "Como saber si un numero es raiz de un polinomio, sustituyendolo en el polinomio y comprobando si el resultado es cero. Muestrame un ejemplo corto.",
    "Que es una ecuacion cuadratica y cual es su forma general Ax al cuadrado + Bx + C = 0. Dame un ejemplo breve.",
    "Como resolver una ecuacion cuadratica incompleta cuando B es cero, usando raiz cuadrada. Muestrame un ejemplo corto.",
    "Como resolver una ecuacion cuadratica incompleta cuando C es cero, sacando la variable como factor comun. Dame un ejemplo breve.",
    "Que es completar el cuadrado en una expresion cuadratica, como paso previo para demostrar una formula. Muestrame un ejemplo corto.",
    "Como se deduce la formula cuadratica a partir de completar el cuadrado, paso a paso. Dame un ejemplo breve de la deduccion.",
    "Como usar la formula cuadratica para encontrar las raices de una ecuacion cuadratica completa. Muestrame un ejemplo corto.",
    "Que es el discriminante de la formula cuadratica y que indica sobre el numero de soluciones (dos, una o ninguna raiz real). Dame un ejemplo breve."};

static const vector<string> TemasNiv6 = {
    "Por que no se puede dividir entre cero y que cuidado hay que tener al trabajar con expresiones algebraicas. Dame un ejemplo breve que muestre el error de dividir entre cero.",
    "Como encontrar el valor de x que hace que un divisor como x menos a sea igual a cero, y por que ese valor debe evitarse al dividir. Muestrame un ejemplo corto.",
    "Como dividir un monomio entre otro monomio, repasando lo que ya vi de exponentes. Dame un ejemplo breve.",
    "Como dividir un polinomio entre un monomio, termino por termino. Muestrame un ejemplo corto.",
    "Como funciona la division larga de un polinomio entre un binomio, paso a paso. Dame un ejemplo breve.",
    "Como hacer una division larga cuando el polinomio tiene un termino faltante, por ejemplo dividir x al cubo + 2x - 3 entre x - 1. Muestrame un ejemplo corto.",
    "Como usar la division sintetica para dividir un polinomio entre un binomio de la forma x menos a, como metodo mas rapido que la division larga. Dame un ejemplo breve.",
    "Practica de division sintetica con un segundo ejemplo distinto al anterior. Muestrame un ejemplo corto.",
    "Como comprobar el resultado de una division de polinomios, multiplicando el cociente por el divisor y sumando el residuo. Dame un ejemplo breve."};

static const vector<string> TemasNiv7 = {
    "Que es un factor comun y como identificarlo entre varios numeros o terminos. Dame un ejemplo breve.",
    "Como sacar factor comun de un polinomio cuando todos los terminos comparten una variable o numero. Muestrame un ejemplo corto.",
    "Como factorizar una diferencia de cuadrados, como x al cuadrado menos 9, usando el producto notable de binomios conjugados que ya vi. Dame un ejemplo breve.",
    "Como multiplicar dos binomios de la forma (x+a)(x+b) y observar que el termino del medio es la suma de a y b. Muestrame un ejemplo corto.",
    "Como observar que el termino final del resultado es el producto de a y b, usando el ejemplo anterior. Dame un ejemplo breve.",
    "Como usar el patron anterior al reves: dado x al cuadrado + bx + c, buscar dos numeros que multiplicados den c y sumados den b. Muestrame un ejemplo corto con numeros positivos.",
    "Como factorizar un trinomio cuando el termino final es negativo, es decir, un numero positivo y uno negativo. Dame un ejemplo breve.",
    "Como factorizar un trinomio cuando el termino del medio es negativo. Muestrame un ejemplo corto.",
    "Como factorizar un trinomio cuando ambos numeros buscados son negativos. Dame un ejemplo breve.",
    "Como combinar factor comun con la factorizacion de un trinomio, sacando primero el factor comun. Muestrame un ejemplo corto.",
    "Como factorizar un polinomio por agrupacion, cuando no hay un factor comun simple entre todos los terminos. Dame un ejemplo breve paso a paso.",
    "Como comprobar una factorizacion, multiplicando de nuevo los factores obtenidos. Muestrame un ejemplo corto."};

static const vector<string> TemasNiv8 = {
    "Cual es el principio del producto cero: si A por B da cero, entonces A es cero o B es cero. Dame un ejemplo breve.",
    "Como usar el principio del producto cero para encontrar las raices de un polinomio ya factorizado en dos binomios. Muestrame un ejemplo corto.",
    "Como factorizar un trinomio cuadratico y luego usar el producto cero para encontrar sus raices. Dame un ejemplo breve.",
    "Como comparar el metodo de factorizacion con la formula cuadratica para comprobar que dan las mismas raices de un trinomio. Muestrame un ejemplo corto que use ambos metodos.",
    "Como identificar si un polinomio cubico tiene factor comun antes de intentar factorizarlo. Dame un ejemplo breve.",
    "Como factorizar un polinomio cubico sacando primero el factor comun, dejando un binomio o trinomio dentro del parentesis. Muestrame un ejemplo corto.",
    "Como factorizar el trinomio o binomio que queda dentro del parentesis, usando los metodos de factorizacion que ya vi. Dame un ejemplo breve.",
    "Como queda un polinomio cubico completamente factorizado en tres factores, por ejemplo x(x-a)(x-b). Muestrame un ejemplo corto paso a paso.",
    "Como usar el principio del producto cero en un polinomio con tres factores para encontrar sus tres raices. Dame un ejemplo breve.",
    "Como comprobar las tres raices de un polinomio cubico, sustituyendolas de nuevo en el polinomio original. Muestrame un ejemplo corto.",
    "Que es el teorema del residuo y como permite saber si x menos a es factor de un polinomio sin dividir completamente. Dame un ejemplo breve.",
    "Como probar numeros enteros (divisores del termino independiente) para encontrar una primera raiz de un polinomio cubico que no tiene factor comun, usando el teorema del residuo para confirmarla. Muestrame un ejemplo corto.",
    "Como usar la division sintetica, ya vista antes, para bajar de un polinomio cubico a un trinomio una vez encontrada la primera raiz. Dame un ejemplo breve.",
    "Como factorizar un polinomio cubico que no tiene factor comun, pero se puede factorizar por agrupacion. Muestrame un ejemplo corto paso a paso.",
    "Como usar la factorizacion por agrupacion para llegar a tres factores y luego encontrar las raices del polinomio. Dame un ejemplo breve.",
    "Como practicar el proceso completo con distintos polinomios cubicos: identificar el metodo de factorizacion, factorizar y encontrar las raices. Muestrame un par de ejemplos breves.",
    "Como resolver un problema donde se da un polinomio cubico sin factorizar y hay que encontrar sus tres raices desde cero, aplicando todo lo que ya vi. Muestrame un ejemplo completo paso a paso."};

// Para indexar por nivel (1..8) sin un switch gigante: TEMARIOS_MATE[nivel-1].
static const vector<string> *TEMARIOS_MATE[8] = {
    &TemasNiv1, &TemasNiv2, &TemasNiv3, &TemasNiv4,
    &TemasNiv5, &TemasNiv6, &TemasNiv7, &TemasNiv8};

// Escena de la clase. Se puede llamar de tres formas:
//
//   1) clase()
//        -> aula principal: usa el temario fijo de programacion (PSeInt/
//           Python/C++), con progreso guardado en progress.txt.
//
//   2) clase("un prompt suelto...")
//        -> "aula extra": el tema es justo ese prompt, sin progreso ni
//           temario (para una pregunta unica, no una secuencia de clases).
//
//   3) clase("", TemasNivN, "nivN")
//        -> aula de nivel CON su propio temario secuencial y su propio
//           progreso guardado aparte (progress_nivN.txt), sin tocar ni
//           el temario principal ni el de otras aulas.
//
// En cualquier caso, clase() sigue devolviendo true/false con el mismo
// significado que las demas escenas: quien la llama debe propagar ese
// valor tal cual (misma dinamica del booleano "a" de main()), por ejemplo:
//
//   bool aula(int nivel)
//   {
//       // ... tu logica de mapa/mundo para esta aula ...
//       return clase("", *TEMARIOS_MATE[nivel - 1], "niv" + to_string(nivel));
//   }
//
// Y en el selector de "page" de main(), su propia rama igual que las demas.
bool clase(const string &promptClase = "", const vector<string> &temarioAula = {}, const string &idAula = "")
{
    float VW = GetScreenWidth() / 100.0f;
    float VH = GetScreenHeight() / 100.0f;

    float frameTime = 0.0f;
    float scale = factorEscala();

    int paginaInputUsuario = 0;

    // Si viene un prompt suelto, es un aula "extra" (una sola pregunta, sin
    // temario ni progreso). Si viene un temarioAula, es un aula de nivel con
    // su propio temario y su propio progreso (idAula identifica cual). Si
    // ninguno de los dos viene, es el aula principal de siempre.
    bool esAulaExtra = !promptClase.empty();
    bool esAulaNivel = !temarioAula.empty();
    const vector<string> *temarioActivo = nullptr;
    // En lugar de una ruta, usamos el ID para nuestra "base de datos"
    string idProgreso = esAulaNivel ? idAula : "principal";

    // Cuanto tiempo (segundos) queda por mostrar el aviso de "espera a que
    // el profesor termine de responder" cuando el alumno presiona ESC
    // mientras esperandoRespuesta es true. Ver el bloque de ESC mas abajo.
    float avisoEsperaProfesor = 0.0f;

    // ---- Temario: cada elemento es el prompt que se le manda a la IA
    //      (Python) para que explique ese tema. El indice de este arreglo
    //      es el "numero de leccion" que se guarda en progress.txt. ----
    static const vector<string> temas = {
        // ---- PSeInt ----
        "Que es un algoritmo y como se escribe uno basico en PSeInt usando Proceso/FinProceso. Muestrame un ejemplo corto que salude al usuario.",
        "Como se declaran variables de tipo Numerico y Caracter en PSeInt. Dame un ejemplo de cada tipo con su declaracion.",
        "Que son los tipos Cadena y Logico en PSeInt y como se declaran variables con ellos. Incluye un ejemplo breve de cada uno.",
        "Como pedir datos al usuario con Leer y mostrar resultados con Escribir en PSeInt. Hazme un ejemplo que pida un nombre y salude con el.",
        "Cuales son los operadores aritmeticos disponibles en PSeInt (suma, resta, multiplicacion, division, modulo). Muestralos en un ejemplo corto.",
        "Cuales son los operadores relacionales en PSeInt (mayor, menor, igual, etc) y como se usan para comparar valores. Dame un ejemplo breve.",
        "Como se usan los operadores logicos Y, O y NO en PSeInt para combinar condiciones. Muestrame un ejemplo que use los operadores relacionales que ya vi.",
        "Como se usa Si-Entonces en PSeInt para tomar una decision simple, sin Sino. Hazme un ejemplo que avise si un numero es positivo.",
        "Como se usa Si-Entonces-Sino en PSeInt para tomar decisiones con dos caminos. Hazme un ejemplo que diga si un numero es par o impar.",
        "Como se anidan varios Si dentro de otro Si en PSeInt para manejar mas de dos casos. Dame un ejemplo que clasifique una nota en A, B o C.",
        "Como funciona Segun-Hacer en PSeInt para elegir entre varias opciones, y en que se diferencia de encadenar varios Si que ya vi. Muestrame un ejemplo que imprima el nombre de un dia segun su numero (1 al 7).",
        "Como funciona el bucle Mientras en PSeInt para repetir instrucciones mientras se cumpla una condicion. Dame un ejemplo de un contador que se detiene al llegar a cierto numero.",
        "Como funciona el bucle Repetir-Hasta Que en PSeInt, y en que se diferencia del Mientras que ya vi. Hazme un ejemplo que pida una contrasena hasta que sea correcta.",
        "Como se usa el bucle Para en PSeInt cuando ya se sabe cuantas veces se va a repetir algo. Muestrame un ejemplo que imprima la tabla de multiplicar de un numero.",
        "Como poner un Si dentro de un bucle en PSeInt para validar datos que el usuario ingresa repetidamente. Dame un ejemplo breve.",
        "Como acumular una suma o un contador dentro de un bucle en PSeInt. Muestrame un ejemplo que sume los numeros del 1 al 100.",
        "Como declarar un arreglo (vector) en PSeInt y llenarlo pidiendo datos al usuario dentro de un bucle Para. Dame un ejemplo breve.",
        "Como recorrer un arreglo ya lleno en PSeInt para encontrar el numero mayor. Muestrame un ejemplo completo.",
        "Como declarar una matriz (arreglo de dos dimensiones) en PSeInt y recorrerla con dos bucles anidados. Hazme un ejemplo que sume todos sus elementos.",
        "Como intercambiar el valor de dos variables usando una variable temporal en PSeInt. Dame un ejemplo breve paso a paso.",
        "Como funciona el algoritmo de ordenamiento burbuja explicado en pseudocodigo PSeInt, usando el intercambio de variables que ya vi. Aplicalo a un arreglo pequeno como ejemplo.",
        "Que es un procedimiento (SubProceso) en PSeInt y como se usa para agrupar instrucciones sin devolver un valor. Dame un ejemplo breve.",
        "Como se declara una funcion en PSeInt, con parametros y un valor de retorno, y en que se diferencia del procedimiento que ya vi. Hazme un ejemplo de una funcion que sume dos numeros.",
        "Cual es la diferencia entre pasar un parametro por valor y por referencia en PSeInt. Muestrame un ejemplo que demuestre la diferencia.",

        // ---- Python ----
        "Que es Python y como luce un programa basico en este lenguaje. Hazme un ejemplo con un print que salude al usuario.",
        "Como se declaran variables en Python con los tipos int y float. Dame un ejemplo breve de cada uno.",
        "Como se usan los tipos str y bool en Python. Muestrame un ejemplo de una variable de cada tipo.",
        "Como funcionan input() y print() en Python para leer y mostrar datos. Hazme un ejemplo que pida el nombre del usuario y lo salude.",
        "Cuales son los operadores aritmeticos en Python (+, -, *, /, //, %, **). Dame un ejemplo corto que los use.",
        "Como funcionan los operadores de comparacion en Python (==, !=, >, <, >=, <=). Muestrame un ejemplo breve.",
        "Como se combinan condiciones en Python usando and, or y not. Dame un ejemplo que use los operadores de comparacion que ya vi.",
        "Como se usa un if simple en Python, sin else. Hazme un ejemplo que avise si un numero es positivo.",
        "Como se usa if-else en Python para tomar decisiones con dos caminos. Hazme un ejemplo que determine si un numero es par o impar.",
        "Como se usa if-elif-else en Python para manejar mas de dos casos. Dame un ejemplo que clasifique una nota en A, B o C.",
        "Como funciona el bucle while en Python. Dame un ejemplo de un contador con una condicion de salida.",
        "Como se usa el bucle for junto con range() en Python. Muestrame un ejemplo que imprima la tabla de multiplicar de un numero.",
        "Para que sirven break y continue dentro de un bucle en Python. Dame un ejemplo breve que use ambos.",
        "Como acumular una suma o un contador dentro de un bucle for en Python. Muestrame un ejemplo que sume los numeros del 1 al 100.",
        "Como se declara una lista en Python y como se le agregan elementos pidiendolos al usuario dentro de un bucle. Hazme un ejemplo breve.",
        "Como recorrer una lista ya llena en Python con un bucle para encontrar el numero mayor. Muestrame un ejemplo completo.",
        "Cuales son los metodos mas usados de las listas en Python: append, remove, sort y len. Muestrame un ejemplo que los use.",
        "Que son las tuplas en Python y en que se diferencian de las listas que ya vi. Dame un ejemplo breve.",
        "Como se declara y recorre un diccionario en Python. Hazme un ejemplo de una agenda de contactos usando nombre como clave.",
        "Como se define una funcion en Python usando def, con parametros y return. Dame un ejemplo de una funcion que sume dos numeros.",
        "Cual es la diferencia entre argumentos posicionales y argumentos por nombre (keyword) al llamar una funcion en Python. Muestrame un ejemplo breve.",
        "Como se usan los valores por defecto en los parametros de una funcion en Python. Dame un ejemplo corto.",
        "Que es el manejo de excepciones con try/except en Python y para que sirve. Hazme un ejemplo que evite un error al dividir entre cero.",
        "Como leer y escribir archivos de texto en Python usando open, read, write y with. Dame un ejemplo que guarde una linea en un archivo.",
        "Como se define una clase en Python usando __init__ y atributos. Muestrame un ejemplo de una clase simple con un atributo.",
        "Como se crea un objeto a partir de una clase en Python y como se llama a uno de sus metodos. Hazme un ejemplo breve.",
        "Como funciona la herencia entre clases en Python. Dame un ejemplo de una clase hija que reutiliza el comportamiento de la clase padre que ya vi.",

        // ---- C++ para programacion competitiva ----
        "Como se estructura un programa basico en C++ (include, using namespace std, funcion main). Dame un ejemplo breve que imprima un saludo con cout.",
        "Como se usan cin y cout en C++ para leer y mostrar datos. Hazme un ejemplo que pida el nombre del usuario y lo salude.",
        "Que es la libreria bits/stdc++.h y por que conviene usarla en programacion competitiva en vez de includes individuales. Muestrame un ejemplo breve.",
        "Cuales son los tipos numericos basicos en C++ (int, float, double, char, bool) y como se declaran variables de cada uno. Dame un ejemplo breve.",
        "Cuales son los operadores aritmeticos y relacionales en C++. Muestrame un ejemplo corto que los use.",
        "Como se combinan condiciones en C++ usando &&, || y !. Dame un ejemplo que use los operadores relacionales que ya vi.",
        "Como se escribe un if-else en C++ usando llaves y parentesis. Hazme un ejemplo que determine si un numero es par o impar.",
        "Como se anidan varios if dentro de otro en C++, o se usa else if, para manejar mas de dos casos. Dame un ejemplo que clasifique una nota en A, B o C.",
        "Como funciona switch-case en C++ y en que se diferencia de encadenar varios if-else que ya vi. Muestrame un ejemplo breve.",
        "Como funciona el operador ternario en C++ (condicion ? valorSiVerdadero : valorSiFalso) para reemplazar un if-else corto. Dame un ejemplo.",
        "Como se escribe un bucle while en C++. Muestrame un ejemplo de un contador con condicion de salida.",
        "Como se escribe un bucle for en C++. Dame un ejemplo que imprima la tabla de multiplicar de un numero.",
        "Como acumular una suma o un contador dentro de un bucle for en C++. Muestrame un ejemplo que sume los numeros del 1 al 100.",
        "Cual es la diferencia entre los tipos int, long long y unsigned en C++, y por que en programacion competitiva se usa long long para evitar overflow. Dame un ejemplo que muestre el problema del overflow con int.",
        "Que hacen ios_base::sync_with_stdio(false) y cin.tie(NULL) en C++ y por que se agregan al inicio del main en programacion competitiva. Dame un ejemplo breve.",
        "Como declarar y recorrer un array de tamano fijo en C++. Hazme un ejemplo que llene el array pidiendo datos al usuario y luego encuentre el numero mayor.",
        "Como declarar y usar un vector en C++ con push_back, y en que se diferencia del array de tamano fijo que ya vi. Dame un ejemplo breve.",
        "Como se recorre un vector en C++ usando el for basado en rango (for (auto x : v)). Muestrame un ejemplo corto.",
        "Como se declara una funcion en C++, indicando tipo de retorno y parametros. Dame un ejemplo de una funcion que sume dos numeros.",
        "Cual es la diferencia entre pasar un parametro por valor y por referencia (&) en C++. Hazme un ejemplo que demuestre la diferencia.",
        "Que es la recursion en C++ (una funcion que se llama a si misma) y por que es util en programacion competitiva. Dame un ejemplo breve de una funcion recursiva simple, como un factorial.",
        "Como se crean constantes en C++ usando #define y const, y cual es la diferencia entre ambos. Dame un ejemplo de cada uno.",
        "Como se crea un alias de tipo en C++ usando using, por ejemplo using ll = long long. Muestrame un ejemplo breve.",
        "Como se usa el tipo string en C++: declaracion, concatenacion, tamano con size() y como extraer partes con substr. Hazme un ejemplo breve.",
        "Que es un pair en C++ y como se accede a sus valores con first y second. Muestrame un ejemplo breve.",
        "Como declarar un vector de pairs en C++ y recorrerlo. Dame un ejemplo corto.",
        "Que es un struct en C++ y como se declara con varios campos. Hazme un ejemplo breve.",
        "Como declarar y recorrer una matriz (array 2D de tamano fijo) en C++. Hazme un ejemplo que sume todos sus elementos.",
        "Como declarar un vector de vectores en C++ para crear una matriz dinamica. Dame un ejemplo que la recorra.",
        "Para que sirven las funciones min, max y swap de la libreria algorithm en C++, usando el intercambio de variables que ya vi antes. Dame un ejemplo breve de cada una.",
        "Como usar sort() de la libreria algorithm para ordenar un vector en C++. Hazme un ejemplo corto.",
        "Para que sirven __gcd y abs en C++ dentro de programacion competitiva. Dame un ejemplo breve de cada una.",
        "Como declarar un map en C++ e insertar y consultar elementos en el. Muestrame un ejemplo breve.",
        "Como declarar un set en C++ e insertar elementos en el, y en que se diferencia del map que ya vi. Dame un ejemplo corto.",
        "Que es una pila (stack) en C++ y como funciona el orden LIFO con push, pop y top. Hazme un ejemplo corto.",
        "Que es una cola (queue) en C++ y como funciona el orden FIFO con push, pop y front, y en que se diferencia de la pila que ya vi. Dame un ejemplo breve.",
        "Que es una priority_queue en C++ y para que sirve en programacion competitiva. Muestrame un ejemplo corto.",
        "Como funcionan los operadores bitwise basicos en C++ (&, |, ^, ~, <<, >>). Muestrame un ejemplo de cada uno.",
        "Que es un bitset en C++ y para que se usa en programacion competitiva. Dame un ejemplo breve.",
        "Que son INT_MAX y LLONG_MAX en C++ (libreria climits) y para que se usan en programacion competitiva. Dame un ejemplo breve."};

    // Ahora que "temas" ya existe, se resuelve el temario activo: el propio
    // de la aula si vino uno (esAulaNivel), o el principal en caso contrario.
    temarioActivo = esAulaNivel ? &temarioAula : &temas;

    // ---- Primera vez que se entra a la clase: arrancar Python y mandar la
    //      primera pregunta segun el temario (leccion guardada en
    //      progress.txt). Si el alumno sale con ESC y vuelve, esto NO se
    //      repite: la conversacion sigue de fondo tal como estaba. ----
    if (!claseIniciada)
    {
        claseIniciada = true;

        pipeClase = init_python();
        if (!pipeClase)
        {
            EncolarDialogo(colaDialogo, "Sistema", "No se pudo iniciar el proceso de Python. " + ultimoErrorPython, RED);
        }
        else
        {
            string primera = leer(pipeClase);
            if (primera.rfind("ERROR:", 0) == 0)
            {
                EncolarDialogo(colaDialogo, "Sistema", "Python reporto un error: " + primera.substr(6), RED);
                close_python(pipeClase);
                pipeClase = nullptr;
            }
            else if (primera != "READY")
            {
                EncolarDialogo(colaDialogo, "Sistema", "Python no respondio correctamente: " + primera, RED);
                close_python(pipeClase);
                pipeClase = nullptr;
            }
            else
            {
                hiloClase = thread(hiloLector, pipeClase);
                claseConectada = true;

                string preguntaInicial;
                if (esAulaExtra)
                {
                    // Aula extra: el tema lo trae quien llamo a clase(prompt),
                    // no hay temario ni progreso que tocar.
                    leccionActual = -1; // no aplica; solo para el log
                    if (promptClase == "Clase Personalizada" || promptClase == "LIBRE" || promptClase == "__LIBRE__")
                    {
                        primeraRespuestaPendiente = false;
                        esperandoRespuesta = false;
                        colaDialogo.clear();
                        if (!historialChatActual.empty())
                        {
                            for (auto &h : historialChatActual)
                            {
                                Color col = BLACK;
                                if (h.first == "Profesor")
                                    col = DARKBLUE;
                                else if (h.first == "Sistema")
                                    col = DARKGRAY;
                                else
                                    col = BLACK;
                                EncolarDialogo(colaDialogo, h.first, h.second, col);
                            }
                            indiceDialogoClase = (int)colaDialogo.size();
                        }
                        else
                        {
                            EncolarDialogo(colaDialogo, "Sistema", "Bienvenido a la Clase Personalizada. Haz cualquier pregunta sobre cualquier tema y area en el recuadro de abajo.", DARKGRAY);
                            indiceDialogoClase = 0;
                        }
                    }
                    else
                    {
                        preguntaInicial = promptClase;
                        escribir(pipeClase, preguntaInicial);
                        RegistrarHistorial(leccionActual, "Tema(aula extra)", preguntaInicial);
                        esperandoRespuesta = true;
                    }
                }
                else
                {
                    // Retoma la leccion donde se quedo el alumno en ESTE
                    // temario (0 si es la primera vez). esAulaNivel decide
                    // si es el progreso principal o el de esta aula en concreto.
                    leccionActual = CargarProgreso(idProgreso);
                    GuardarProgreso(idProgreso, leccionActual);
                    if (leccionActual >= (int)temarioActivo->size())
                        leccionActual = (int)temarioActivo->size() - 1;

                    preguntaInicial = (*temarioActivo)[leccionActual];

                    // Ya no se pre-avanza el progreso al arrancar: ahora solo
                    // se avanza de leccion cuando el profesor (IA) manda la
                    // senal NEXT_CLASS (ver bloque que procesa esa senal mas
                    // abajo), asi que aqui basta con lo ya guardado arriba
                    // (CargarProgreso/GuardarProgreso con leccionActual): si
                    // el alumno cierra el juego a mitad de la explicacion,
                    // al volver retoma esta MISMA leccion, sin saltarsela.
                    escribir(pipeClase, preguntaInicial);
                    RegistrarHistorial(leccionActual,
                                       esAulaNivel ? ("Tema[" + idAula + "]") : "Tema",
                                       preguntaInicial);
                    esperandoRespuesta = true;
                }
            }
        }
    }

    while (!WindowShouldClose())
    {
        if (IsWindowResized())
        {
            VW = GetScreenWidth() / 100.0f;
            VH = GetScreenHeight() / 100.0f;
            scale = factorEscala();
        }
        if (actualizarFade())
            return true;

        // ---- Drenar lo que llego de Python desde el ultimo frame ----
        {
            lock_guard<mutex> lock(colaMutex);
            while (!colaRespuestas.empty())
            {
                LineaIA li = colaRespuestas.front();
                colaRespuestas.pop();

                if (li.tipo == "ERROR")
                {
                    EncolarDialogo(colaDialogo, "Sistema", "Error: " + li.contenido, RED);
                    esperandoRespuesta = false;
                }
                else if (li.tipo == "RESPUESTA")
                {
                    // Ya viene sin "$$...$$": Python se encargo de separarlas.
                    string texto = decodificar(li.contenido);
                    if (!texto.empty())
                    {
                        EncolarDialogo(colaDialogo, "Profesor", texto, DARKBLUE);
                        RegistrarHistorial(leccionActual, "Profesor", texto);
                        if (esAulaExtra && (promptClase == "Clase Personalizada" || promptClase == "LIBRE" || promptClase == "__LIBRE__"))
                        {
                            historialChatActual.push_back({"Profesor", texto});
                            GuardarChat(idChatActual, tituloChatActual, historialChatActual);
                        }
                    }
                    esperandoRespuesta = false;

                    // Mientras no hayamos recibido NEXT_CLASS, pedimos al alumno que ingrese su respuesta;
                    // si ya supero la clase, se le invita a seguir escribiendo sus dudas.
                    if (!nivelListoParaAvanzar)
                    {
                        if (primeraRespuestaPendiente)
                        {
                            primeraRespuestaPendiente = false;
                        }
                        EncolarDialogo(colaDialogo, "Sistema", "Ingresa tu respuesta en el recuadro de abajo.", DARKGRAY);
                    }
                    else
                    {
                        EncolarDialogo(colaDialogo, "Sistema", "Ya puedes escribir tu duda sobre este tema en el recuadro de abajo.", DARKGRAY);
                    }
                }
                else if (li.tipo == "NEXT_CLASS")
                {
                    // El profesor confirmo que el alumno ya domina esta leccion.
                    if (!nivelListoParaAvanzar)
                    {
                        nivelListoParaAvanzar = true;

                        if (!esAulaExtra && temarioActivo && !temarioActivo->empty())
                        {
                            int siguienteLeccion = leccionActual + 1;
                            if (siguienteLeccion >= (int)temarioActivo->size())
                                siguienteLeccion = (int)temarioActivo->size() - 1;
                            GuardarProgreso(idProgreso, siguienteLeccion);

                            if (leccionActual >= 0 && leccionActual < (int)temarioActivo->size())
                                RegistrarConocimientoAprendido((*temarioActivo)[leccionActual]);
                        }

                        // Si justo antes se encolo "Ingresa tu respuesta...", lo quitamos para no confundir
                        if (!colaDialogo.empty() && colaDialogo.back().quien == "Sistema" &&
                            colaDialogo.back().texto == "Ingresa tu respuesta en el recuadro de abajo.")
                        {
                            colaDialogo.pop_back();
                        }

                        // Una vez alcanzado NEXT_CLASS, se le permite escribir sus dudas sobre el tema
                        EncolarDialogo(colaDialogo, "Sistema",
                                       "Ya puedes escribir tu duda sobre este tema en el recuadro de abajo.",
                                       DARKGRAY);
                    }
                }
                else if (li.tipo == "TITULO")
                {
                    if (!li.contenido.empty())
                    {
                        tituloChatActual = li.contenido;
                        GuardarChat(idChatActual, tituloChatActual, historialChatActual);
                    }
                }
                else if (li.tipo == "PIZARRA")
                {
                    Texture2D nueva = LoadTexture(li.contenido.c_str());
                    if (nueva.id != 0)
                    {
                        if (hayFormula)
                            UnloadTexture(texturaFormula);
                        texturaFormula = nueva;
                        hayFormula = true;
                    }
                    else
                    {
                        EncolarDialogo(colaDialogo, "Sistema", "No se pudo cargar la pizarra: " + li.contenido, RED);
                    }
                }
            }
        }

        bool hayDialogoPendiente = (indiceDialogoClase < (int)colaDialogo.size());

        if (fadeState == FADE_NONE)
        {
            if (IsKeyPressed(KEY_ESCAPE) && esperandoRespuesta)
            {
                // El profesor (Python) todavia esta a mitad de una llamada a
                // Groq: escribir "EXIT" y hacer join() del hilo lector aqui
                // congelaria el juego hasta que esa llamada termine, porque
                // Python no lee el "EXIT" pendiente hasta que acaba de
                // procesar la pregunta actual. En vez de eso, se ignora el
                // ESC y se le avisa al alumno por un par de segundos.
                avisoEsperaProfesor = 2.0f;
            }
            else if (IsKeyPressed(KEY_ESCAPE))
            {
                // ---- El progreso YA NO se avanza aqui: eso solo pasa cuando
                //      llega la senal NEXT_CLASS (ver el bloque que la
                //      procesa mas arriba). Si el alumno sale con ESC sin
                //      haber recibido esa senal, se queda en la MISMA
                //      leccion y la retoma la proxima vez que entre. ----

                // ---- Cerrar Python: se le avisa con "EXIT" y se espera a que termine ----
                if (claseConectada && pipeClase)
                    escribir(pipeClase, "EXIT");
                if (hiloClase.joinable())
                    hiloClase.join();
                if (pipeClase)
                {
                    close_python(pipeClase);
                    pipeClase = nullptr;
                }

                // ---- Resetear el estado de la escena para que la proxima vez
                //      que se entre a "clase" arranque de cero: nuevo proceso
                //      de Python y la siguiente leccion del temario. ----
                claseConectada = false;
                claseIniciada = false;
                primeraRespuestaPendiente = true;
                nivelListoParaAvanzar = false;
                esperandoRespuesta = false;
                entradaUsuarioClase.clear();
                paginaInputUsuario = 0;
                colaDialogo.clear();
                indiceDialogoClase = 0;
                hayDialogoPendiente = false;
                {
                    lock_guard<mutex> lock(colaMutex);
                    while (!colaRespuestas.empty())
                        colaRespuestas.pop();
                }
                if (hayFormula)
                {
                    UnloadTexture(texturaFormula);
                    hayFormula = false;
                }

                fadeState = FADE_OUT;
                nextPage = paginaRetornoClase;
            }
            // ---- Dialogo: avanzar pagina, o escribir/enviar un mensaje ----
            // ---- Dialogo: avanzar/retroceder pagina, o escribir/enviar un mensaje ----
            else if (hayDialogoPendiente)
            {
                bool avanzar = IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT) ||
                               IsKeyPressed(KEY_ENTER) || IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
                bool retroceder = IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT);

                if (avanzar)
                {
                    indiceDialogoClase++;
                    hayDialogoPendiente = (indiceDialogoClase < (int)colaDialogo.size());
                }
                else if (retroceder)
                {
                    if (indiceDialogoClase > 0)
                        indiceDialogoClase--;
                }
            }
            else if (claseConectada && !esperandoRespuesta)
            {
                int maxWidth = 0, fontSize = 0, maxLines = 0;
                ObtenerDimensionesDialogo(maxWidth, fontSize, maxLines);
                vector<string> lineasInput = ObtenerLineasInput(fuenteChat, entradaUsuarioClase, maxWidth, fontSize);
                int totalPaginasInput = ((int)lineasInput.size() + maxLines - 1) / maxLines;
                if (totalPaginasInput < 1)
                    totalPaginasInput = 1;

                if ((IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT)) &&
                    !colaDialogo.empty() && indiceDialogoClase > 0 && entradaUsuarioClase.empty())
                {
                    indiceDialogoClase--;
                }
                else
                {
                    // Navegacion de paginas de input si hay muchas lineas escritas.
                    // Se usa IsKeyPressedRepeat ademas de IsKeyPressed para que, igual
                    // que al escribir texto normal (que si repite solo al mantener la
                    // tecla presionada gracias al callback de caracteres de GLFW), estas
                    // flechas tambien avancen la pagina mientras se mantienen presionadas
                    // y no solo con pulsaciones sueltas.
                    if (IsKeyPressed(KEY_UP) || IsKeyPressedRepeat(KEY_UP) ||
                        IsKeyPressed(KEY_PAGE_UP) || IsKeyPressedRepeat(KEY_PAGE_UP))
                    {
                        if (paginaInputUsuario > 0)
                            paginaInputUsuario--;
                    }
                    else if (IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN) ||
                             IsKeyPressed(KEY_PAGE_DOWN) || IsKeyPressedRepeat(KEY_PAGE_DOWN))
                    {
                        if (paginaInputUsuario < totalPaginasInput - 1)
                            paginaInputUsuario++;
                    }

                    int tecla = GetCharPressed();
                    bool huboCambioTexto = false;
                    while (tecla > 0)
                    {
                        if (tecla >= 32 && entradaUsuarioClase.size() < 4000)
                        {
                            AgregarUTF8(entradaUsuarioClase, tecla);
                            huboCambioTexto = true;
                        }
                        tecla = GetCharPressed();
                    }

                    // GetCharPressed() (el callback de caracteres de GLFW) no reporta de
                    // forma fiable la barra espaciadora en todas las plataformas/backends
                    // -- por eso "no se veia" el espacio aunque el resto de teclas si
                    // funcionaban. Se maneja aparte con IsKeyPressed/IsKeyPressedRepeat,
                    // igual que el backspace, para que SI aparezca y ademas repita al
                    // mantenerla presionada.
                    if ((IsKeyPressed(KEY_SPACE) || IsKeyPressedRepeat(KEY_SPACE)) &&
                        entradaUsuarioClase.size() < 4000)
                    {
                        entradaUsuarioClase += ' ';
                        huboCambioTexto = true;
                    }

                    // IsKeyPressedRepeat hace que el backspace repita igual que las demas
                    // teclas (que ya repetian solas via GetCharPressed) en vez de borrar
                    // un solo caracter por cada pulsacion suelta.
                    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) &&
                        !entradaUsuarioClase.empty())
                    {
                        BorrarUltimoCaracterUTF8(entradaUsuarioClase);
                        huboCambioTexto = true;
                    }

                    bool shiftPresionado = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

                    if (IsKeyPressed(KEY_ENTER))
                    {
                        if (shiftPresionado)
                        {
                            if (entradaUsuarioClase.size() < 4000)
                            {
                                entradaUsuarioClase += '\n';
                                huboCambioTexto = true;
                            }
                        }
                        else
                        {
                            bool soloEspacios = true;
                            for (char c : entradaUsuarioClase)
                            {
                                if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
                                {
                                    soloEspacios = false;
                                    break;
                                }
                            }

                            if (!soloEspacios)
                            {
                                if (esAulaExtra && (promptClase == "Clase Personalizada" || promptClase == "LIBRE" || promptClase == "__LIBRE__"))
                                {
                                    if (historialChatActual.empty())
                                    {
                                        escribir(pipeClase, "TITULO:" + entradaUsuarioClase);
                                    }
                                    historialChatActual.push_back({"Tu", entradaUsuarioClase});
                                    GuardarChat(idChatActual, tituloChatActual, historialChatActual);
                                }
                                escribir(pipeClase, entradaUsuarioClase);
                                EncolarDialogo(colaDialogo, "Tu", entradaUsuarioClase, BLACK);
                                RegistrarHistorial(leccionActual, "Alumno", entradaUsuarioClase);
                                esperandoRespuesta = true;
                                entradaUsuarioClase.clear();
                                paginaInputUsuario = 0;
                            }
                        }
                    }

                    if (huboCambioTexto)
                    {
                        vector<string> nuevasLineas = ObtenerLineasInput(fuenteChat, entradaUsuarioClase, maxWidth, fontSize);
                        paginaInputUsuario = (int)(nuevasLineas.size() - 1) / maxLines;
                    }
                }
            }
        }

        frameTime += vel_act;

        // Rectangulos de los "props" del salon, en pantalla (se reutilizan
        // para posicionar encima el texto del dialogo y la imagen de la
        // pizarra, ademas de para dibujar los props en si).
        Rectangle pizarraRect = {4 * VW / 1.87f, 5 * VH / 1.03f,
                                 VW * (float)Pizarra.width / 1.87f, VH * (float)Pizarra.height / 1.03f};
        Rectangle dialogoRect = {2 * VW / 1.87f, 76 * VH / 1.03f,
                                 VW * (float)Dialogo.width / 1.87f, VH * (float)Dialogo.height / 1.03f};

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTexturePro(ClaseFondo, {0, 0, (float)ClaseFondo.width, (float)ClaseFondo.height}, {0, 0, VW * 105.0f, VH * 105.0f}, {0, 0}, 0, WHITE);
        DrawTexturePro(Pizarra, {0, 0, (float)Pizarra.width, (float)Pizarra.height}, pizarraRect, {0, 0}, 0, WHITE);
        DrawTexturePro(Dialogo, {0, 0, (float)Dialogo.width, (float)Dialogo.height}, dialogoRect, {0, 0}, 0, WHITE);
        DrawTextureEx(profe[(int)frameTime % 10], {158 * VW / 1.87f, 70 * VH / 1.03f}, 0, MAP_SCALE_BASE * scale, WHITE);

        // ---- Pizarra: la formula/imagen mas reciente que mando Python, en
        //      modo "contain" (sin deformarse) dentro del marco de la pizarra. ----
        if (hayFormula)
        {
            float margen = pizarraRect.width * 0.08f;
            Rectangle areaDisponible = {
                pizarraRect.x + margen, pizarraRect.y + margen,
                pizarraRect.width - margen * 2.0f, pizarraRect.height - margen * 2.0f};

            float escalaFormula = fminf(areaDisponible.width / (float)texturaFormula.width,
                                        areaDisponible.height / (float)texturaFormula.height);

            float anchoDibujo = texturaFormula.width * escalaFormula;
            float altoDibujo = texturaFormula.height * escalaFormula;

            Rectangle origenFormula = {0, 0, (float)texturaFormula.width, (float)texturaFormula.height};
            Rectangle destinoFormula = {
                areaDisponible.x + (areaDisponible.width - anchoDibujo) / 2.0f,
                areaDisponible.y + (areaDisponible.height - altoDibujo) / 2.0f,
                anchoDibujo, altoDibujo};

            DrawTexturePro(texturaFormula, origenFormula, destinoFormula, {0, 0}, 0.0f, WHITE);
        }

        // ---- Dialogo: pagina actual (bloques de <=50 caracteres, estilo
        //      Undertale) o la caja de texto para que el alumno escriba. ----
        {
            int fontSize = (int)(26 * scale);
            if (fontSize < 14)
                fontSize = 14;
            int maxWidth = (int)(dialogoRect.width * 0.88f);
            int maxLines = 0;
            ObtenerDimensionesDialogo(maxWidth, fontSize, maxLines);
            float textX = dialogoRect.x + dialogoRect.width * 0.03f;
            float textY = dialogoRect.y + dialogoRect.height * 0.15f;

            if (hayDialogoPendiente && indiceDialogoClase >= 0 && indiceDialogoClase < (int)colaDialogo.size())
            {
                const PaginaDialogo &actual = colaDialogo[indiceDialogoClase];
                string etiqueta = actual.quien + ": ";
                float y = textY;
                for (auto &linea : EnvolverTextoMultilinea(fuenteChat, etiqueta + actual.texto, maxWidth, fontSize))
                {
                    DrawTextEx(fuenteChat, linea.c_str(), {textX, y}, (float)fontSize, 1.0f, actual.color);
                    y += fontSize + 6;
                }

                if (((int)(GetTime() * 2) % 2) == 0)
                {
                    if (indiceDialogoClase > 0 && indiceDialogoClase < (int)colaDialogo.size() - 1)
                    {
                        DrawTextEx(fuenteChat, "<  v",
                                    {dialogoRect.x + dialogoRect.width * 0.86f, dialogoRect.y + dialogoRect.height * 0.78f},
                                    (float)fontSize, 1.0f, DARKGRAY);
                    }
                    else if (indiceDialogoClase > 0)
                    {
                        DrawTextEx(fuenteChat, "<",
                                    {dialogoRect.x + dialogoRect.width * 0.90f, dialogoRect.y + dialogoRect.height * 0.78f},
                                    (float)fontSize, 1.0f, DARKGRAY);
                    }
                    else
                    {
                        DrawTextEx(fuenteChat, "v",
                                    {dialogoRect.x + dialogoRect.width * 0.90f, dialogoRect.y + dialogoRect.height * 0.78f},
                                    (float)fontSize, 1.0f, DARKGRAY);
                    }
                }
            }
            else if (esperandoRespuesta)
            {
                DrawTextEx(fuenteChat, "El profesor esta pensando...", {textX, textY}, (float)fontSize, 1.0f, DARKGRAY);
            }
            else if (claseConectada)
            {
                vector<string> lineasInput = ObtenerLineasInput(fuenteChat, entradaUsuarioClase, maxWidth, fontSize);
                int totalPaginasInput = ((int)lineasInput.size() + maxLines - 1) / maxLines;
                if (totalPaginasInput < 1)
                    totalPaginasInput = 1;
                if (paginaInputUsuario >= totalPaginasInput)
                    paginaInputUsuario = totalPaginasInput - 1;
                if (paginaInputUsuario < 0)
                    paginaInputUsuario = 0;

                int inicioLinea = paginaInputUsuario * maxLines;
                int finLinea = (int)fmin(inicioLinea + maxLines, (int)lineasInput.size());

                float y = textY;
                for (int i = inicioLinea; i < finLinea; i++)
                {
                    DrawTextEx(fuenteChat, lineasInput[i].c_str(), {textX, y}, (float)fontSize, 1.0f, BLACK);
                    y += fontSize + 6;
                }

                int ultimaPagina = (int)(lineasInput.size() - 1) / maxLines;
                if (paginaInputUsuario == ultimaPagina)
                {
                    if (((int)(GetTime() * 2) % 2) == 0)
                    {
                        int lastIdx = (int)lineasInput.size() - 1;
                        float lineaWidth = MeasureTextEx(fuenteChat, lineasInput[lastIdx].c_str(), (float)fontSize, 1.0f).x;
                        float cx = textX + lineaWidth + 2;
                        float cy = textY + (lastIdx - inicioLinea) * (fontSize + 6);
                        DrawLine((int)cx, (int)cy, (int)cx, (int)(cy + fontSize), BLACK);
                    }
                }

                if (totalPaginasInput > 1)
                {
                    string indPag = "(Pag. " + to_string(paginaInputUsuario + 1) + "/" + to_string(totalPaginasInput) + ")";
                    DrawTextEx(fuenteChat, indPag.c_str(),
                                {dialogoRect.x + dialogoRect.width * 0.82f, dialogoRect.y + dialogoRect.height * 0.80f},
                                (float)(fontSize * 0.75f), 1.0f, DARKGRAY);
                }
            }
        }

        if (avisoEsperaProfesor > 0.0f)
        {
            avisoEsperaProfesor -= GetFrameTime();

            float scaleAviso = factorEscala();
            int fsAviso = (int)(18 * scaleAviso);
            if (fsAviso < 12)
                fsAviso = 12;
            string txtAviso = "Espera a que el profesor termine de responder...";
            Vector2 tamAviso = MeasureTextEx(fuenteChat, txtAviso.c_str(), (float)fsAviso, 1.0f);
            float padXAviso = 14 * scaleAviso, padYAviso = 8 * scaleAviso;
            float boxWAviso = tamAviso.x + padXAviso * 2.0f, boxHAviso = tamAviso.y + padYAviso * 2.0f;
            float posXAviso = GetScreenWidth() - boxWAviso - (20 * scaleAviso);
            float posYAviso = 20 * scaleAviso;
            DrawRectangle((int)posXAviso, (int)posYAviso, (int)boxWAviso, (int)boxHAviso, Color{40, 40, 40, 220});
            DrawTextEx(fuenteChat, txtAviso.c_str(),
                       {posXAviso + padXAviso, posYAviso + padYAviso}, (float)fsAviso, 1.0f, Color{255, 210, 120, 255});
        }
        else if (fadeState == FADE_NONE)
        {
            DibujarPromptEsquina("ESC", "para salir");
        }

        dibujarFade();
        EndDrawing();
    }
    return false;
}

bool info()
{
    // x,y = offset del mapa, en unidades de diseno (SIN escalar).
    // Se calculan para que WORLD_SPAWN quede exactamente en el centro
    // de la pantalla actual, sea cual sea su ancho/alto/aspect-ratio.
    float scaleInicial = factorEscala();
    float x, y;
    if (GX2 == 99999999 || GY2 == 99999999)
    {
        GX2 = (GetScreenWidth() / 2.0f) / scaleInicial - WORLD_SPAWN_X_INFO;
        GY2 = (GetScreenHeight() / 2.0f) / scaleInicial - WORLD_SPAWN_Y_INFO;
    }
    x = GX2;
    y = GY2;

    // Rectangulos de colision, en unidades de diseno (identicos a los originales).
    Rectangle col[12];
    col[0] = {0, 0, 175, 2660};
    col[1] = {0, 2135, 3380, 525};
    col[2] = {0, 0, 3380, 515};
    col[3] = {3205, 0, 175, 2660};
    col[4] = {350, 555, 335, 400};
    col[5] = {810, 380, 265, 1575};
    col[6] = {1235, 380, 265, 1575};
    col[7] = {1640, 380, 265, 1575};
    col[8] = {2040, 380, 265, 1575};
    col[9] = {2435, 380, 265, 1575};
    col[10] = {2820, 380, 265, 1575};
    col[11] = {300, 970, 125, 165};

    Rectangle Exit = {2425, 2005, 530, 130};
    float frameTime = 0.0f;
    float playerFrameTime = 0.0f; // temporizador de animacion del jugador
    long double OX = 0.0f, OY = 0.0f;

    float scale = factorEscala();
    float playerSize = PLAYER_SIZE_BASE * scale;
    // Punto de anclaje del jugador en pantalla: SIEMPRE el centro exacto,
    // sin offset. El sprite se dibuja centrado aqui. La hitbox (Rectangle
    // player) se calcula aparte, aplicandole el offset, para poder moverla
    // respecto al sprite sin mover el sprite.
    float playerAnchorX = GetScreenWidth() / 2.0f;
    float playerAnchorY = GetScreenHeight() / 2.0f;
    Rectangle player = {
        playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
        playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
        playerSize,
        playerSize};

    while (!WindowShouldClose())
    {
        // --- Recalcular escala y jugador cada frame (por si la ventana cambio) ---
        // --- Si la ventana cambio de tamano, el jugador pudo haber
        //     quedado "atrapado" dentro de una pared (porque su
        //     tamano en pantalla crecio/decrecio). Lo empujamos hasta
        //     la posicion valida mas cercana usando busqueda en espiral
        //     sobre el offset del mapa (x, y), en unidades de diseno. ---
        if (IsWindowResized())
        {
            scale = factorEscala();
            playerSize = PLAYER_SIZE_BASE * scale;
            playerAnchorX = GetScreenWidth() / 2.0f;
            playerAnchorY = GetScreenHeight() / 2.0f;
            player = {
                playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
                playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
                playerSize,
                playerSize};
            if (colisionEnPosicion(col, 11, x, y, scale, player))
            {
                const float PASO = 4.0f;     // paso de busqueda (unid. de diseno)
                const int MAX_ANILLOS = 400; // limite de seguridad
                bool resuelto = false;

                for (int anillo = 1; anillo <= MAX_ANILLOS && !resuelto; anillo++)
                {
                    for (int dx = -anillo; dx <= anillo && !resuelto; dx++)
                    {
                        for (int dy = -anillo; dy <= anillo && !resuelto; dy++)
                        {
                            // solo el borde del anillo, no el interior (mas eficiente)
                            if (abs(dx) != anillo && abs(dy) != anillo)
                                continue;

                            float nx = x + dx * PASO;
                            float ny = y + dy * PASO;

                            if (!colisionEnPosicion(col, 12, nx, ny, scale, player))
                            {
                                x = nx;
                                y = ny;
                                resuelto = true;
                            }
                        }
                    }
                }
            }
        }

        // --- Actualizar la transicion de fundido; mientras fadeState no sea
        //     FADE_NONE, el jugador esta "congelado" (sin mover camara ni
        //     animarse) para que la transicion se vea limpia. ---
        if (actualizarFade())
            return true;

        if (fadeState == FADE_NONE && IsKeyPressed(KEY_ESCAPE))
        {
            fadeState = FADE_OUT;
            nextPage = "menu";
        }

        bool jugadorMoviendose = false;
        if (fadeState == FADE_NONE)
        {
            if (IsKeyDown(KEY_W))
            {
                if (!colisionEnPosicion(col, 12, x, y + MOVE_SPEED_BASE, scale, player))
                    y += MOVE_SPEED_BASE;
                lastDir = 'W';
            }
            if (IsKeyDown(KEY_A))
            {
                if (!colisionEnPosicion(col, 12, x + MOVE_SPEED_BASE, y, scale, player))
                    x += MOVE_SPEED_BASE;
                lastDir = 'A';
            }
            if (IsKeyDown(KEY_S))
            {
                if (!colisionEnPosicion(col, 12, x, y - MOVE_SPEED_BASE, scale, player))
                    y -= MOVE_SPEED_BASE;
                lastDir = 'S';
            }
            if (IsKeyDown(KEY_D))
            {
                if (!colisionEnPosicion(col, 12, x - MOVE_SPEED_BASE, y, scale, player))
                    x -= MOVE_SPEED_BASE;
                lastDir = 'D';
            }

            jugadorMoviendose = IsKeyDown(KEY_W) || IsKeyDown(KEY_A) || IsKeyDown(KEY_S) || IsKeyDown(KEY_D);
        }

        int playerFrame = 0; // quieto -> siempre 1.png (indice 0)
        if (jugadorMoviendose)
        {
            playerFrameTime += PLAYER_ANIM_SPEED;
            playerFrame = (int)playerFrameTime;
            playerFrame %= 4;
        }
        else
        {
            playerFrameTime = 0.0f;
        }

        Texture2D playerSprite = dirArray(lastDir)[playerFrame];

        // --- Distancia jugador <-> profe, en unidades de diseno (una vez por frame) ---
        // Posicion del jugador en el "espacio local del mapa" (despejando el
        // centro de pantalla, que es donde siempre se dibuja el jugador).
        float jugadorLocalX = (GetScreenWidth() / 2.0f) / scale - x;
        float jugadorLocalY = (GetScreenHeight() / 2.0f) / scale - y;

        // Centro del sprite del profe, tambien en el espacio local del mapa.
        float profeCentroX = PROFE_LOCAL_X + (PROFE_W_PX * MAP_SCALE_BASE) / 2.0f;
        float profeCentroY = PROFE_LOCAL_Y + (PROFE_H_PX * MAP_SCALE_BASE) / 2.0f;

        OX = jugadorLocalX - profeCentroX;
        OY = jugadorLocalY - profeCentroY;

        frameTime += vel_act;

        float distanceProfe = sqrt(OX * OX + OY * OY);

        Color player_color = BLUE;
        if (distanceProfe <= 250.0f * scale)
        {
            if (IsKeyPressed(KEY_E))
            {
                GX2 = x;
                GY2 = y;
                paginaRetornoClase = "info"; // el ESC de clase() debe volver aqui
                fadeState = FADE_OUT;        // empieza a oscurecerse; el cambio de pagina real
                nextPage = "clase";          // ocurre en actualizarFade() cuando llegue a negro total
            }
        }

        if (fadeState == FADE_NONE && colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
        {

            if (IsKeyPressed(KEY_E))
            {
                fadeState = FADE_OUT; // empieza a oscurecerse; el cambio de pagina real
                nextPage = "home1";   // ocurre en actualizarFade() cuando llegue a negro total
                GX2 = x;
                GY2 = y;
            }
        }

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTextureEx(mapa_piso1, {(x + 1560) * scale, (y + 305) * scale}, 0, MAP_SCALE_BASE * scale, WHITE);
        DrawTextureEx(mapa_info, {x * scale, y * scale}, 0, MAP_SCALE_BASE * scale, WHITE);
        DrawTextureEx(profe[(int)frameTime % 10], {(x + 300) * scale, (y + 970) * scale}, 0, MAP_SCALE_BASE * scale, WHITE);
        // DrawRectangle((Exit.x+x)*scale, (Exit.y+y)*scale, Exit.width*scale, Exit.height*scale, Color(200, 50, 75, 180));
        // for (int i=0; i<11; i++) DrawRectangle((col[i].x+x)*scale, (col[i].y+y)*scale, col[i].width*scale, col[i].height*scale, Color(200, 50, 75, 180));
        // El Rectangle "player" es la hitbox (puede estar offseteada respecto
        // al jugador via HITBOX_OFFSET_X/Y_BASE). El sprite en cambio SIEMPRE
        // se dibuja centrado en playerAnchorX/Y (el centro real de pantalla),
        // para que mover la hitbox no mueva el sprite. IMPORTANTE: la escala
        // usada para calcular el offset de centrado (playerDrawScale) tiene
        // que ser EXACTAMENTE la misma que la escala pasada a DrawTextureEx.
        float playerDrawScale = MAP_SCALE_BASE * scale * PLAYER_DRAW_SCALE_MULT;
        Vector2 playerDrawPos = {
            playerAnchorX - (playerSprite.width * playerDrawScale) / 2.0f,
            playerAnchorY - (playerSprite.height * playerDrawScale) / 2.0f};
        DrawTextureEx(playerSprite, playerDrawPos, 0.0f, playerDrawScale, WHITE);

        // Minimapa en la esquina superior derecha
        DibujarMinimapa(mapa_info, x, y, scale, mapa_piso1, 1560.0f, 305.0f, PROFE_LOCAL_X, PROFE_LOCAL_Y);

        if (fadeState == FADE_NONE)
        {
            if (distanceProfe <= 250.0f * scale)
            {
                DibujarPromptInteractivo("E", "para hablar con el profesor");
            }
            else if (colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
            {
                DibujarPromptInteractivo("E", "para salir");
            }
        }

        dibujarFade(); // velo negro de la transicion, siempre encima de todo

        EndDrawing();
    }
    return false;
}

bool home1()
{
    // x,y = offset del mapa, en unidades de diseno (SIN escalar).
    // Se calculan para que WORLD_SPAWN quede exactamente en el centro
    // de la pantalla actual, sea cual sea su ancho/alto/aspect-ratio.
    float scaleInicial = factorEscala();
    if (GX1 == 99999999 || GY1 == 99999999)
    {
        GX1 = (GetScreenWidth() / 2.0f) / scaleInicial - WORLD_SPAWN_X_H1;
        GY1 = (GetScreenHeight() / 2.0f) / scaleInicial - WORLD_SPAWN_Y_H1;
    }
    float x = GX1;
    float y = GY1;

    // Rectangulos de colision, en unidades de diseno (identicos a los originales).
    Rectangle col[14];
    col[0] = {1645, 0, 205, 2355};
    col[1] = {0, 1830, 1645, 525};
    col[2] = {0, 2355, 175, 1970};
    col[3] = {0, 4325, 1820, 515};
    col[4] = {1820, 4325, 175, 4680};
    col[5] = {1995, 9000, 1025, 55};
    col[6] = {3020, 4900, 175, 4105};
    col[7] = {3195, 4900, 1485, 515};
    col[8] = {4675, 2355, 55, 2545};
    col[9] = {3055, 1840, 1625, 515};
    col[10] = {3055, 0, 175, 1840};
    col[11] = {1850, -50, 1205, 55};
    col[12] = {2510, 105, 25, 2210};
    col[13] = {2535, 190, 520, 55};

    Rectangle Exit = {875, 2355, 510, 120};
    float playerFrameTime = 0.0f; // temporizador de animacion del jugador

    float scale = factorEscala();
    float playerSize = PLAYER_SIZE_BASE * scale;
    // Punto de anclaje del jugador en pantalla: SIEMPRE el centro exacto,
    // sin offset. El sprite se dibuja centrado aqui. La hitbox (Rectangle
    // player) se calcula aparte, aplicandole el offset, para poder moverla
    // respecto al sprite sin mover el sprite.
    float playerAnchorX = GetScreenWidth() / 2.0f;
    float playerAnchorY = GetScreenHeight() / 2.0f;
    Rectangle player = {
        playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
        playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
        playerSize,
        playerSize};

    while (!WindowShouldClose())
    {
        // --- Recalcular escala y jugador cada frame (por si la ventana cambio) ---
        // --- Si la ventana cambio de tamano, el jugador pudo haber
        //     quedado "atrapado" dentro de una pared (porque su
        //     tamano en pantalla crecio/decrecio). Lo empujamos hasta
        //     la posicion valida mas cercana usando busqueda en espiral
        //     sobre el offset del mapa (x, y), en unidades de diseno. ---
        if (IsWindowResized())
        {
            scale = factorEscala();
            playerSize = PLAYER_SIZE_BASE * scale;
            playerAnchorX = GetScreenWidth() / 2.0f;
            playerAnchorY = GetScreenHeight() / 2.0f;
            player = {
                playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
                playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
                playerSize,
                playerSize};
            if (colisionEnPosicion(col, 14, x, y, scale, player))
            {
                const float PASO = 4.0f;     // paso de busqueda (unid. de diseno)
                const int MAX_ANILLOS = 400; // limite de seguridad
                bool resuelto = false;

                for (int anillo = 1; anillo <= MAX_ANILLOS && !resuelto; anillo++)
                {
                    for (int dx = -anillo; dx <= anillo && !resuelto; dx++)
                    {
                        for (int dy = -anillo; dy <= anillo && !resuelto; dy++)
                        {
                            // solo el borde del anillo, no el interior (mas eficiente)
                            if (abs(dx) != anillo && abs(dy) != anillo)
                                continue;

                            float nx = x + dx * PASO;
                            float ny = y + dy * PASO;

                            if (!colisionEnPosicion(col, 14, nx, ny, scale, player))
                            {
                                x = nx;
                                y = ny;
                                resuelto = true;
                            }
                        }
                    }
                }
            }
        }

        // --- Actualizar la transicion de fundido; mientras fadeState no sea
        //     FADE_NONE, el jugador esta "congelado" (sin mover camara ni
        //     animarse) para que la transicion se vea limpia. ---
        if (actualizarFade())
            return true;

        if (fadeState == FADE_NONE && IsKeyPressed(KEY_ESCAPE))
        {
            fadeState = FADE_OUT;
            nextPage = "menu";
        }

        bool jugadorMoviendose = false;
        if (fadeState == FADE_NONE)
        {
            if (IsKeyDown(KEY_W))
            {
                if (!colisionEnPosicion(col, 14, x, y + MOVE_SPEED_BASE, scale, player))
                    y += MOVE_SPEED_BASE;
                lastDir = 'W';
            }
            if (IsKeyDown(KEY_A))
            {
                if (!colisionEnPosicion(col, 14, x + MOVE_SPEED_BASE, y, scale, player))
                    x += MOVE_SPEED_BASE;
                lastDir = 'A';
            }
            if (IsKeyDown(KEY_S))
            {
                if (!colisionEnPosicion(col, 14, x, y - MOVE_SPEED_BASE, scale, player))
                    y -= MOVE_SPEED_BASE;
                lastDir = 'S';
            }
            if (IsKeyDown(KEY_D))
            {
                if (!colisionEnPosicion(col, 14, x - MOVE_SPEED_BASE, y, scale, player))
                    x -= MOVE_SPEED_BASE;
                lastDir = 'D';
            }

            jugadorMoviendose = IsKeyDown(KEY_W) || IsKeyDown(KEY_A) || IsKeyDown(KEY_S) || IsKeyDown(KEY_D);
        }

        int playerFrame = 0; // quieto -> siempre 1.png (indice 0)
        if (jugadorMoviendose)
        {
            playerFrameTime += PLAYER_ANIM_SPEED;
            playerFrame = (int)playerFrameTime;
            playerFrame %= 4;
        }
        else
        {
            playerFrameTime = 0.0f;
        }

        Texture2D playerSprite = dirArray(lastDir)[playerFrame];

        if (fadeState == FADE_NONE && colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
        {

            if (IsKeyPressed(KEY_E))
            {
                fadeState = FADE_OUT; // empieza a oscurecerse; el cambio de pagina real
                nextPage = "info";    // ocurre en actualizarFade() cuando llegue a negro total
                GX1 = x;
                GY1 = y;
            }
        }

        // ---- Escaleras al 2do piso: se disparan SOLAS al pisarlas, sin
        //      tecla E. "puedeCambiarPiso" evita que el cambio se repita
        //      en bucle mientras el jugador sigue parado ahi: se pone en
        //      false justo al disparar, y solo vuelve a true cuando el
        //      jugador ya no esta pisando el rectangulo (chequeado en la
        //      escena de destino, home2()). ----
        bool enEscaleras = (fadeState == FADE_NONE) &&
                           colisionEnPosicion((Rectangle[]){To_Home2}, 1, x, y, scale, player);
        if (enEscaleras)
        {

            if (puedeCambiarPiso)
            {
                puedeCambiarPiso = false;
                fadeState = FADE_OUT;
                nextPage = "home2";
                GX1 = x;
                GY1 = y;
            }
        }
        else if (fadeState == FADE_NONE)
        {
            puedeCambiarPiso = true;
        }

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTextureEx(mapa_piso1, {x * scale, y * scale}, 0, MAP_SCALE_BASE * scale, WHITE);
        // DrawRectangle((Exit.x+x)*scale, (Exit.y+y)*scale, Exit.width*scale, Exit.height*scale, Color(200, 50, 75, 180));
        //  for (int i=0; i<11; i++) DrawRectangle((col[i].x+x)*scale, (col[i].y+y)*scale, col[i].width*scale, col[i].height*scale, Color(200, 50, 75, 180));
        //  El Rectangle "player" es la hitbox (puede estar offseteada respecto
        //  al jugador via HITBOX_OFFSET_X/Y_BASE). El sprite en cambio SIEMPRE
        //  se dibuja centrado en playerAnchorX/Y (el centro real de pantalla),
        //  para que mover la hitbox no mueva el sprite.
        float playerDrawScale = MAP_SCALE_BASE * scale * PLAYER_DRAW_SCALE_MULT;
        Vector2 playerDrawPos = {
            playerAnchorX - (playerSprite.width * playerDrawScale) / 2.0f,
            playerAnchorY - (playerSprite.height * playerDrawScale) / 2.0f};
        DrawTextureEx(playerSprite, playerDrawPos, 0.0f, playerDrawScale, WHITE);

        // Minimapa en la esquina superior derecha
        DibujarMinimapa(mapa_piso1, x, y, scale);
        // DrawRectangle((Exit.x+x)*scale, (Exit.y+y)*scale, Exit.width*scale, Exit.height*scale, Color(200, 50, 75, 180));

        if (fadeState == FADE_NONE && colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
        {
            DibujarPromptInteractivo("E", "para entrar");
        }

        dibujarFade(); // velo negro de la transicion, siempre encima de todo

        EndDrawing();
    }
    return false;
}

// ============================================================
//  HOME2 -- 2do piso: 8 puertas (una por aula de nivel) + escaleras
//           de vuelta a home1. Sin profesores aqui.
// ============================================================
bool home2()
{
    float scaleInicial = factorEscala();
    if (GXH2 == 99999999 || GYH2 == 99999999)
    {
        GXH2 = (GetScreenWidth() / 2.0f) / scaleInicial - WORLD_SPAWN_X_H2;
        GYH2 = (GetScreenHeight() / 2.0f) / scaleInicial - WORLD_SPAWN_Y_H2;
    }
    float x = GXH2;
    float y = GYH2;

    float playerFrameTime = 0.0f;

    float scale = factorEscala();
    float playerSize = PLAYER_SIZE_BASE * scale;
    float playerAnchorX = GetScreenWidth() / 2.0f;
    float playerAnchorY = GetScreenHeight() / 2.0f;
    Rectangle player = {
        playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
        playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
        playerSize,
        playerSize};

    while (!WindowShouldClose())
    {
        if (IsWindowResized())
        {
            scale = factorEscala();
            playerSize = PLAYER_SIZE_BASE * scale;
            playerAnchorX = GetScreenWidth() / 2.0f;
            playerAnchorY = GetScreenHeight() / 2.0f;
            player = {
                playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
                playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
                playerSize,
                playerSize};
            if (colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), x, y, scale, player))
            {
                const float PASO = 4.0f;
                const int MAX_ANILLOS = 400;
                bool resuelto = false;
                for (int anillo = 1; anillo <= MAX_ANILLOS && !resuelto; anillo++)
                {
                    for (int dx = -anillo; dx <= anillo && !resuelto; dx++)
                    {
                        for (int dy = -anillo; dy <= anillo && !resuelto; dy++)
                        {
                            if (abs(dx) != anillo && abs(dy) != anillo)
                                continue;
                            float nx = x + dx * PASO;
                            float ny = y + dy * PASO;
                            if (!colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), nx, ny, scale, player))
                            {
                                x = nx;
                                y = ny;
                                resuelto = true;
                            }
                        }
                    }
                }
            }
        }

        if (actualizarFade())
            return true;

        if (fadeState == FADE_NONE && IsKeyPressed(KEY_ESCAPE))
        {
            fadeState = FADE_OUT;
            nextPage = "menu";
        }

        bool jugadorMoviendose = false;
        if (fadeState == FADE_NONE)
        {
            if (IsKeyDown(KEY_W))
            {
                if (!colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), x, y + MOVE_SPEED_BASE, scale, player))
                    y += MOVE_SPEED_BASE;
                lastDir = 'W';
            }
            if (IsKeyDown(KEY_A))
            {
                if (!colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), x + MOVE_SPEED_BASE, y, scale, player))
                    x += MOVE_SPEED_BASE;
                lastDir = 'A';
            }
            if (IsKeyDown(KEY_S))
            {
                if (!colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), x, y - MOVE_SPEED_BASE, scale, player))
                    y -= MOVE_SPEED_BASE;
                lastDir = 'S';
            }
            if (IsKeyDown(KEY_D))
            {
                if (!colisionEnPosicion(COL_HOME2.data(), (int)COL_HOME2.size(), x - MOVE_SPEED_BASE, y, scale, player))
                    x -= MOVE_SPEED_BASE;
                lastDir = 'D';
            }
            jugadorMoviendose = IsKeyDown(KEY_W) || IsKeyDown(KEY_A) || IsKeyDown(KEY_S) || IsKeyDown(KEY_D);
        }

        int playerFrame = 0;
        if (jugadorMoviendose)
        {
            playerFrameTime += PLAYER_ANIM_SPEED;
            playerFrame = (int)playerFrameTime;
            playerFrame %= 4;
        }
        else
        {
            playerFrameTime = 0.0f;
        }
        Texture2D playerSprite = dirArray(lastDir)[playerFrame];

        // ---- 8 puertas de entrada, una por aula de nivel ----
        int puertaCercana = -1;
        if (fadeState == FADE_NONE)
        {
            for (int i = 0; i < 8; i++)
            {
                if (colisionEnPosicion((Rectangle[]){ENTRADA_AULA[i]}, 1, x, y, scale, player))
                {
                    puertaCercana = i;
                    if (IsKeyPressed(KEY_E))
                    {
                        GXH2 = x;
                        GYH2 = y;
                        fadeState = FADE_OUT;
                        nextPage = "aula" + to_string(i + 1);
                    }
                    break;
                }
            }
        }

        // ---- Escaleras de vuelta a home1 (auto-trigger, sin tecla E) ----
        bool enEscaleras = (fadeState == FADE_NONE) &&
                           colisionEnPosicion((Rectangle[]){To_Home1}, 1, x, y, scale, player);
        if (enEscaleras)
        {

            if (puedeCambiarPiso)
            {
                puedeCambiarPiso = false;
                fadeState = FADE_OUT;
                nextPage = "home1";
                GXH2 = x;
                GYH2 = y;
            }
        }
        else if (fadeState == FADE_NONE)
        {
            puedeCambiarPiso = true;
        }

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTextureEx(mapa_home2, {x * scale, y * scale}, 0, MAP_SCALE_BASE * scale, WHITE);

        float playerDrawScale = MAP_SCALE_BASE * scale * PLAYER_DRAW_SCALE_MULT;
        Vector2 playerDrawPos = {
            playerAnchorX - (playerSprite.width * playerDrawScale) / 2.0f,
            playerAnchorY - (playerSprite.height * playerDrawScale) / 2.0f};
        DrawTextureEx(playerSprite, playerDrawPos, 0.0f, playerDrawScale, WHITE);

        // Minimapa en la esquina superior derecha
        DibujarMinimapa(mapa_home2, x, y, scale);

        if (fadeState == FADE_NONE && puertaCercana >= 0)
        {
            DibujarPromptInteractivo("E", "para entrar a Nivel " + to_string(puertaCercana + 1));
        }

        dibujarFade();
        EndDrawing();
    }
    return false;
}

// ============================================================
//  AULA DE NIVEL (Niv_1 .. Niv_8) -- una sola funcion generica para
//  las 8, indexada por "nivel" (1..8). Cada una tiene: su propia
//  textura (assets/img/mapas/aulaN.png), sus propias colisiones, un
//  profesor que da su propio temario de matematicas (con su propio
//  progreso, independiente del de las demas aulas), y una salida de
//  vuelta a home2.
// ============================================================
bool aula(int nivel)
{
    int idx = nivel - 1; // TEMARIOS_MATE, COL_AULA, etc. son 0-indexados

    float scaleInicial = factorEscala();
    if (GXAula[idx] == 99999999 || GYAula[idx] == 99999999)
    {
        GXAula[idx] = (GetScreenWidth() / 2.0f) / scaleInicial - WORLD_SPAWN_X_AULA[idx];
        GYAula[idx] = (GetScreenHeight() / 2.0f) / scaleInicial - WORLD_SPAWN_Y_AULA[idx];
    }
    float x = GXAula[idx];
    float y = GYAula[idx];

    vector<Rectangle> &col = COL_AULA[idx];
    Rectangle Exit = EXIT_AULA[idx];

    float frameTime = 0.0f;
    float playerFrameTime = 0.0f;

    float scale = factorEscala();
    float playerSize = PLAYER_SIZE_BASE * scale;
    float playerAnchorX = GetScreenWidth() / 2.0f;
    float playerAnchorY = GetScreenHeight() / 2.0f;
    Rectangle player = {
        playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
        playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
        playerSize,
        playerSize};

    while (!WindowShouldClose())
    {
        if (IsWindowResized())
        {
            scale = factorEscala();
            playerSize = PLAYER_SIZE_BASE * scale;
            playerAnchorX = GetScreenWidth() / 2.0f;
            playerAnchorY = GetScreenHeight() / 2.0f;
            player = {
                playerAnchorX - playerSize / 2.0f + HITBOX_OFFSET_X_BASE * scale,
                playerAnchorY - playerSize / 2.0f + HITBOX_OFFSET_Y_BASE * scale,
                playerSize,
                playerSize};
            if (colisionEnPosicion(col.data(), (int)col.size(), x, y, scale, player))
            {
                const float PASO = 4.0f;
                const int MAX_ANILLOS = 400;
                bool resuelto = false;
                for (int anillo = 1; anillo <= MAX_ANILLOS && !resuelto; anillo++)
                {
                    for (int dx = -anillo; dx <= anillo && !resuelto; dx++)
                    {
                        for (int dy = -anillo; dy <= anillo && !resuelto; dy++)
                        {
                            if (abs(dx) != anillo && abs(dy) != anillo)
                                continue;
                            float nx = x + dx * PASO;
                            float ny = y + dy * PASO;
                            if (!colisionEnPosicion(col.data(), (int)col.size(), nx, ny, scale, player))
                            {
                                x = nx;
                                y = ny;
                                resuelto = true;
                            }
                        }
                    }
                }
            }
        }

        if (actualizarFade())
            return true;

        if (fadeState == FADE_NONE && IsKeyPressed(KEY_ESCAPE))
        {
            fadeState = FADE_OUT;
            nextPage = "menu";
        }

        bool jugadorMoviendose = false;
        if (fadeState == FADE_NONE)
        {
            if (IsKeyDown(KEY_W))
            {
                if (!colisionEnPosicion(col.data(), (int)col.size(), x, y + MOVE_SPEED_BASE, scale, player))
                    y += MOVE_SPEED_BASE;
                lastDir = 'W';
            }
            if (IsKeyDown(KEY_A))
            {
                if (!colisionEnPosicion(col.data(), (int)col.size(), x + MOVE_SPEED_BASE, y, scale, player))
                    x += MOVE_SPEED_BASE;
                lastDir = 'A';
            }
            if (IsKeyDown(KEY_S))
            {
                if (!colisionEnPosicion(col.data(), (int)col.size(), x, y - MOVE_SPEED_BASE, scale, player))
                    y -= MOVE_SPEED_BASE;
                lastDir = 'S';
            }
            if (IsKeyDown(KEY_D))
            {
                if (!colisionEnPosicion(col.data(), (int)col.size(), x - MOVE_SPEED_BASE, y, scale, player))
                    x -= MOVE_SPEED_BASE;
                lastDir = 'D';
            }
            jugadorMoviendose = IsKeyDown(KEY_W) || IsKeyDown(KEY_A) || IsKeyDown(KEY_S) || IsKeyDown(KEY_D);
        }

        int playerFrame = 0;
        if (jugadorMoviendose)
        {
            playerFrameTime += PLAYER_ANIM_SPEED;
            playerFrame = (int)playerFrameTime;
            playerFrame %= 4;
        }
        else
        {
            playerFrameTime = 0.0f;
        }
        Texture2D playerSprite = dirArray(lastDir)[playerFrame];

        // --- Distancia jugador <-> profe de esta aula ---
        float jugadorLocalX = (GetScreenWidth() / 2.0f) / scale - x;
        float jugadorLocalY = (GetScreenHeight() / 2.0f) / scale - y;
        float profeCentroX = PROFE_LOCAL_X_AULA[idx] + (PROFE_W_PX * MAP_SCALE_BASE) / 2.0f;
        float profeCentroY = PROFE_LOCAL_Y_AULA[idx] + (PROFE_H_PX * MAP_SCALE_BASE) / 2.0f;
        float OX = jugadorLocalX - profeCentroX;
        float OY = jugadorLocalY - profeCentroY;

        frameTime += vel_act;
        float distanceProfe = sqrt(OX * OX + OY * OY);

        if (fadeState == FADE_NONE && distanceProfe <= 250.0f * scale)
        {
            if (IsKeyPressed(KEY_E))
            {
                GXAula[idx] = x;
                GYAula[idx] = y;
                paginaRetornoClase = "aula" + to_string(nivel); // el ESC de clase() vuelve a esta aula
                fadeState = FADE_OUT;
                nextPage = "claseNiv" + to_string(nivel);
            }
        }

        if (fadeState == FADE_NONE && colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
        {
            if (IsKeyPressed(KEY_E))
            {
                fadeState = FADE_OUT;
                nextPage = "home2";
                GXAula[idx] = x;
                GYAula[idx] = y;
            }
        }

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTextureEx(mapa_aula[idx], {x * scale, y * scale}, 0, MAP_SCALE_BASE * scale, WHITE);
        DrawTextureEx(profe[(int)frameTime % 10],
                      {(x + PROFE_LOCAL_X_AULA[idx]) * scale, (y + PROFE_LOCAL_Y_AULA[idx]) * scale},
                      0, MAP_SCALE_BASE * scale, WHITE);

        float playerDrawScale = MAP_SCALE_BASE * scale * PLAYER_DRAW_SCALE_MULT;
        Vector2 playerDrawPos = {
            playerAnchorX - (playerSprite.width * playerDrawScale) / 2.0f,
            playerAnchorY - (playerSprite.height * playerDrawScale) / 2.0f};
        DrawTextureEx(playerSprite, playerDrawPos, 0.0f, playerDrawScale, WHITE);

        // Minimapa en la esquina superior derecha
        DibujarMinimapa(mapa_aula[idx], x, y, scale, Texture2D{0}, 0.0f, 0.0f, PROFE_LOCAL_X_AULA[idx], PROFE_LOCAL_Y_AULA[idx]);

        if (fadeState == FADE_NONE)
        {
            if (distanceProfe <= 250.0f * scale)
            {
                DibujarPromptInteractivo("E", "para hablar con el profesor");
            }
            else if (colisionEnPosicion((Rectangle[]){Exit}, 1, x, y, scale, player))
            {
                DibujarPromptInteractivo("E", "para salir");
            }
        }

        dibujarFade();
        EndDrawing();
    }
    return false;
}

// ============================================================
//  SELECTOR DE CHATS EN CLASE PERSONALIZADA
// ============================================================
bool selectorChats()
{
    int paginaActualChats = 0;
    const int chatsPorPagina = 5;

    while (!WindowShouldClose())
    {
        if (actualizarFade())
            return true;

        float VW = GetScreenWidth() / 100.0f;
        float VH = GetScreenHeight() / 100.0f;
        float scale = factorEscala();
        Vector2 mouse = GetMousePosition();

        vector<InfoChat> lista = CargarListaChats();
        int totalChats = (int)lista.size();
        int totalPaginas = (totalChats + chatsPorPagina - 1) / chatsPorPagina;
        if (totalPaginas == 0)
            totalPaginas = 1;
        if (paginaActualChats >= totalPaginas)
            paginaActualChats = totalPaginas - 1;

        Rectangle btnNuevoChat = {25 * VW, 20 * VH, 50 * VW, 7 * VH};
        Rectangle btnVolver = {25 * VW, 84 * VH, 50 * VW, 6 * VH};

        Rectangle btnAnt = {25 * VW, 76 * VH, 23 * VW, 5 * VH};
        Rectangle btnSig = {52 * VW, 76 * VH, 23 * VW, 5 * VH};

        bool clicIzq = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);

        if (fadeState == FADE_NONE)
        {
            if (IsKeyPressed(KEY_ESCAPE))
            {
                fadeState = FADE_OUT;
                nextPage = "menu";
            }
            else if (CheckCollisionPointRec(mouse, btnNuevoChat) && clicIzq)
            {
                idChatActual = ObtenerSiguienteIdChat();
                tituloChatActual = "Nuevo Chat #" + to_string(idChatActual);
                historialChatActual.clear();
                paginaRetornoClase = "selectorChats";
                fadeState = FADE_OUT;
                nextPage = "clasePersonalizada";
            }
            else if (CheckCollisionPointRec(mouse, btnVolver) && clicIzq)
            {
                fadeState = FADE_OUT;
                nextPage = "menu";
            }
            else if (totalPaginas > 1 && CheckCollisionPointRec(mouse, btnAnt) && clicIzq && paginaActualChats > 0)
            {
                paginaActualChats--;
            }
            else if (totalPaginas > 1 && CheckCollisionPointRec(mouse, btnSig) && clicIzq && paginaActualChats < totalPaginas - 1)
            {
                paginaActualChats++;
            }
            else
            {
                int inicio = paginaActualChats * chatsPorPagina;
                int fin = fmin(inicio + chatsPorPagina, totalChats);
                for (int i = inicio; i < fin; i++)
                {
                    float yPos = (30 + (i - inicio) * 9) * VH;
                    Rectangle rChat = {25 * VW, yPos, 50 * VW, 7 * VH};
                    if (CheckCollisionPointRec(mouse, rChat) && clicIzq)
                    {
                        idChatActual = lista[i].id;
                        tituloChatActual = lista[i].titulo;
                        historialChatActual = lista[i].historial;
                        paginaRetornoClase = "selectorChats";
                        fadeState = FADE_OUT;
                        nextPage = "clasePersonalizada";
                        break;
                    }
                }
            }
        }

        BeginDrawing();
        ClearBackground(Color{18, 18, 26, 255});

        int tituloSize = (int)(32 * scale);
        if (tituloSize < 18)
            tituloSize = 18;
        DrawTextEx(fuenteChat, "CLASE PERSONALIZADA - CHATS", {25 * VW, 10 * VH}, (float)tituloSize, 1.0f, WHITE);

        auto dibujarBoton = [&](Rectangle r, const char *texto, Color base)
        {
            bool hover = CheckCollisionPointRec(mouse, r);
            Color relleno = hover ? Color{(unsigned char)fminf(base.r + 35, 255), (unsigned char)fminf(base.g + 35, 255), (unsigned char)fminf(base.b + 35, 255), 255} : base;
            DrawRectangleRec(r, relleno);
            DrawRectangleLinesEx(r, 2, WHITE);
            int fs = (int)(20 * scale);
            if (fs < 13)
                fs = 13;
            Vector2 medida = MeasureTextEx(fuenteChat, texto, (float)fs, 1.0f);
            DrawTextEx(fuenteChat, texto, {r.x + (r.width - medida.x) / 2.0f, r.y + (r.height - medida.y) / 2.0f}, (float)fs, 1.0f, WHITE);
        };

        dibujarBoton(btnNuevoChat, "+ Nueva Clase", Color{30, 130, 80, 255});

        int inicio = paginaActualChats * chatsPorPagina;
        int fin = fmin(inicio + chatsPorPagina, totalChats);
        for (int i = inicio; i < fin; i++)
        {
            float yPos = (30 + (i - inicio) * 9) * VH;
            Rectangle rChat = {25 * VW, yPos, 50 * VW, 7 * VH};
            string txt = "Clase #" + to_string(lista[i].id) + ": " + lista[i].titulo;
            dibujarBoton(rChat, txt.c_str(), Color{40, 60, 90, 255});
        }

        if (totalPaginas > 1)
        {
            dibujarBoton(btnAnt, "< Anterior", (paginaActualChats > 0) ? DARKBLUE : DARKGRAY);
            dibujarBoton(btnSig, "Siguiente >", (paginaActualChats < totalPaginas - 1) ? DARKBLUE : DARKGRAY);
        }

        dibujarBoton(btnVolver, "Volver al Menu", DARKGRAY);

        dibujarFade();
        EndDrawing();
    }
    return false;
}

// ============================================================
//  MENU PRINCIPAL
// ============================================================
// Primera pantalla que ve el alumno. No depende de ningun asset nuevo
// (solo texto y rectangulos) para no requerir mas arte. Muestra en que
// leccion se quedo (si ya jugo antes) y permite reiniciar el progreso
// sin tener que borrar el archivo a mano.
bool menu()
{
    bool confirmandoReinicio = false;

    while (!WindowShouldClose())
    {
        if (actualizarFade())
            return true;

        float VW = GetScreenWidth() / 100.0f;
        float VH = GetScreenHeight() / 100.0f;
        float scale = factorEscala();
        Vector2 mouse = GetMousePosition();

        int leccionGuardada = CargarProgreso("principal");

        Rectangle btnJugar = {35 * VW, 36 * VH, 30 * VW, 8 * VH};
        Rectangle btnClasePers = {35 * VW, 47 * VH, 30 * VW, 8 * VH};
        Rectangle btnReiniciar = {35 * VW, 58 * VH, 30 * VW, 8 * VH};
        Rectangle btnSalir = {35 * VW, 69 * VH, 30 * VW, 8 * VH};

        Rectangle btnConfirmarSi = {36 * VW, 84 * VH, 13 * VW, 6 * VH};
        Rectangle btnConfirmarNo = {51 * VW, 84 * VH, 13 * VW, 6 * VH};

        bool clicIzq = IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
        bool salir = false;

        if (fadeState == FADE_NONE)
        {
            if (!confirmandoReinicio)
            {
                if (CheckCollisionPointRec(mouse, btnJugar) && clicIzq)
                {
                    fadeState = FADE_OUT;
                    nextPage = "home1";
                }
                else if (CheckCollisionPointRec(mouse, btnClasePers) && clicIzq)
                {
                    paginaRetornoClase = "selectorChats";
                    fadeState = FADE_OUT;
                    nextPage = "selectorChats";
                }
                else if (CheckCollisionPointRec(mouse, btnReiniciar) && clicIzq)
                {
                    confirmandoReinicio = true; // pide confirmar antes de borrar el avance
                }
                else if (CheckCollisionPointRec(mouse, btnSalir) && clicIzq)
                {
                    salir = true;
                }
            }
            else
            {
                // ---- Confirmacion de reinicio: Y / clic = si, N / ESC / clic = cancelar ----
                if (IsKeyPressed(KEY_Y) || (CheckCollisionPointRec(mouse, btnConfirmarSi) && clicIzq))
                {
                    BorrarTodaLaInformacionUsuario();
                    confirmandoReinicio = false;
                }
                else if (IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ESCAPE) || (CheckCollisionPointRec(mouse, btnConfirmarNo) && clicIzq))
                {
                    confirmandoReinicio = false;
                }
            }
        }

        if (salir)
        {
            CloseWindow();
            return false;
        }

        BeginDrawing();
        ClearBackground(Color{18, 18, 26, 255});

        int tituloSize = (int)(64 * scale);
        if (tituloSize < 24)
            tituloSize = 24;
        DrawTextEx(fuenteChat, "JTG", {38 * VW, 18 * VH}, (float)tituloSize, 2.0f, WHITE);

        int subSize = (int)(20 * scale);
        if (subSize < 12)
            subSize = 12;

        auto dibujarBoton = [&](Rectangle r, const char *texto, Color base)
        {
            bool hover = CheckCollisionPointRec(mouse, r);
            Color relleno = hover ? Color{(unsigned char)fminf(base.r + 35, 255), (unsigned char)fminf(base.g + 35, 255), (unsigned char)fminf(base.b + 35, 255), 255} : base;
            DrawRectangleRec(r, relleno);
            DrawRectangleLinesEx(r, 2, WHITE);
            int fs = (int)(22 * scale);
            if (fs < 14)
                fs = 14;
            Vector2 medida = MeasureTextEx(fuenteChat, texto, (float)fs, 1.0f);
            DrawTextEx(fuenteChat, texto, {r.x + (r.width - medida.x) / 2.0f, r.y + (r.height - medida.y) / 2.0f}, (float)fs, 1.0f, WHITE);
        };

        dibujarBoton(btnJugar, "Jugar", DARKBLUE);
        dibujarBoton(btnClasePers, "Clase Personalizada", Color{30, 110, 140, 255});
        dibujarBoton(btnReiniciar, "Reiniciar progreso", Color{130, 40, 40, 255});
        dibujarBoton(btnSalir, "Salir", DARKGRAY);

        if (confirmandoReinicio)
        {
            int fs = (int)(19 * scale);
            if (fs < 12)
                fs = 12;
            const char *aviso = "Se borrara TODA la informacion del usuario y bases de datos.";
            Vector2 medidaAviso = MeasureTextEx(fuenteChat, aviso, (float)fs, 1.0f);
            DrawTextEx(fuenteChat, aviso,
                       {(GetScreenWidth() - medidaAviso.x) / 2.0f, 79 * VH}, (float)fs, 1.0f, Color{245, 110, 110, 255});

            dibujarBoton(btnConfirmarSi, "Si, borrar (Y)", Color{180, 40, 40, 255});
            dibujarBoton(btnConfirmarNo, "Cancelar (N)", Color{70, 70, 85, 255});
        }

        dibujarFade();
        EndDrawing();
    }
    return false;
}

int main()
{
    float screenWidth = 1000;
    float screenHeight = 562.5;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(screenWidth, screenHeight, "Juego");
    SetWindowMinSize(640, 360); // evita que la escala se vuelva absurdamente pequena
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);

    bool a = 1;
    mapa_info = LoadTexture("assets/img/mapas/Info-C.png");
    mapa_piso1 = LoadTexture("assets/img/mapas/home1.png");

    // ---- 2do piso: home2 + 8 aulas de matematicas ----
    mapa_home2 = LoadTexture("assets/img/mapas/home2.png");
    mapa_aula[0] = LoadTexture("assets/img/mapas/aula1.png");
    mapa_aula[1] = LoadTexture("assets/img/mapas/aula2.png");
    mapa_aula[2] = LoadTexture("assets/img/mapas/aula3.png");
    mapa_aula[3] = LoadTexture("assets/img/mapas/aula4.png");
    mapa_aula[4] = LoadTexture("assets/img/mapas/aula5.png");
    mapa_aula[5] = LoadTexture("assets/img/mapas/aula6.png");
    mapa_aula[6] = LoadTexture("assets/img/mapas/aula7.png");
    mapa_aula[7] = LoadTexture("assets/img/mapas/aula8.png");

    profe[0] = LoadTexture("assets/img/sprites/profe/1.png");
    profe[1] = LoadTexture("assets/img/sprites/profe/2.png");
    profe[2] = LoadTexture("assets/img/sprites/profe/3.png");
    profe[3] = LoadTexture("assets/img/sprites/profe/4.png");
    profe[4] = LoadTexture("assets/img/sprites/profe/5.png");
    profe[5] = LoadTexture("assets/img/sprites/profe/4.png");
    profe[6] = LoadTexture("assets/img/sprites/profe/5.png");
    profe[7] = LoadTexture("assets/img/sprites/profe/2.png");
    profe[8] = LoadTexture("assets/img/sprites/profe/1.png");
    profe[9] = LoadTexture("assets/img/sprites/profe/6.png");
    profe[10] = LoadTexture("assets/img/sprites/profe/1.png");

    // Sprites del jugador: 4 perspectivas (W/A/S/D) x 4 frames de animacion.
    playerW[0] = LoadTexture("assets/img/sprites/player/W/1.png");
    playerW[1] = LoadTexture("assets/img/sprites/player/W/2.png");
    playerW[2] = LoadTexture("assets/img/sprites/player/W/3.png");
    playerW[3] = LoadTexture("assets/img/sprites/player/W/4.png");

    playerA[0] = LoadTexture("assets/img/sprites/player/A/1.png");
    playerA[1] = LoadTexture("assets/img/sprites/player/A/2.png");
    playerA[2] = LoadTexture("assets/img/sprites/player/A/3.png");
    playerA[3] = LoadTexture("assets/img/sprites/player/A/4.png");

    playerS[0] = LoadTexture("assets/img/sprites/player/S/1.png");
    playerS[1] = LoadTexture("assets/img/sprites/player/S/2.png");
    playerS[2] = LoadTexture("assets/img/sprites/player/S/3.png");
    playerS[3] = LoadTexture("assets/img/sprites/player/S/4.png");

    playerD[0] = LoadTexture("assets/img/sprites/player/D/1.png");
    playerD[1] = LoadTexture("assets/img/sprites/player/D/2.png");
    playerD[2] = LoadTexture("assets/img/sprites/player/D/3.png");
    playerD[3] = LoadTexture("assets/img/sprites/player/D/4.png");

    ClaseFondo = LoadTexture("assets/img/mapas/clase.png");
    Pizarra = LoadTexture("assets/img/objets/pizarra.png");
    Dialogo = LoadTexture("assets/img/objets/dialogo.png");

    // Fuente del dialogo de la clase (misma que usaba el chat de pizarra).
    fuenteChat = LoadChatFont("assets/Fonts/DejaVuSans.ttf", 80);

    while (!WindowShouldClose() && a)
    {
        if (page == "menu")
            a = menu();
        else if (page == "selectorChats")
            a = selectorChats();
        else if (page == "home1")
            a = home1();
        else if (page == "info")
            a = info();
        else if (page == "clase")
            a = clase();
        else if (page == "clasePersonalizada")
            a = clase("Clase Personalizada");
        else if (page == "home2")
            a = home2();
        else if (page.rfind("aula", 0) == 0)
            a = aula(stoi(page.substr(4)));
        else if (page.rfind("claseNiv", 0) == 0)
        {
            int nivel = stoi(page.substr(8));
            a = clase("", *TEMARIOS_MATE[nivel - 1], "niv" + to_string(nivel));
        }
        else
            a = menu();
    }

    // ---- Cierre ordenado de la conversacion con Python, si llego a abrirse ----
    if (claseConectada && pipeClase)
    {
        escribir(pipeClase, "EXIT");
    }
    if (hiloClase.joinable())
        hiloClase.join();
    if (pipeClase)
    {
        close_python(pipeClase);
        pipeClase = nullptr;
    }

    UnloadFont(fuenteChat);
    CloseWindow();
    return 0;
}