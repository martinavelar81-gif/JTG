import sys
import os
import io
import re
import json
import traceback
from textwrap import dedent

# Forzar que stdout/stdin usen UTF-8 sin importar la codificacion por defecto del sistema
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
sys.stdin = io.TextIOWrapper(sys.stdin.buffer, encoding='utf-8', newline='\n')

from dotenv import load_dotenv
from groq import Groq

# matplotlib se importa de forma perezosa (ver _cargar_matplotlib mas abajo):
# cargarlo aqui arriba anadia ~0.5-1.5s al arranque de este proceso, retrasando
# el inicio de CADA clase aunque esa clase nunca use la pizarra con formulas.
_plt_cache = None


def _cargar_matplotlib():
    """Importa matplotlib solo la primera vez que se necesita dibujar algo
    en la pizarra. Llamadas siguientes devuelven el modulo ya cargado."""
    global _plt_cache
    if _plt_cache is None:
        import matplotlib
        matplotlib.use("Agg")  # sin ventana propia: solo generar archivos PNG
        import matplotlib.pyplot as plt
        _plt_cache = plt
    return _plt_cache


# Carga las variables definidas en el archivo .env (mismo directorio que este script)
load_dotenv()

client = Groq(api_key=os.environ.get("GROQ_API_KEY", ""))

MODELO = "openai/gpt-oss-120b"
MODELO_ANALISIS = "openai/gpt-oss-120b"  # solo para el resumen pedagogico de cierre, mas abajo
MODELO_FILTRO = "openai/gpt-oss-20b"    # modelo ligero para evaluar relevancia tematica (0-100%)

# Carpeta donde se guardan las imagenes de la pizarra. C++ debe leer los PNG
# desde aqui (la ruta completa se le manda en cada linea "PIZARRA:").
CARPETA_SCRIPT = os.path.dirname(os.path.abspath(__file__))
CARPETA_PIZARRA = os.path.join(CARPETA_SCRIPT, "pizarra")
os.makedirs(CARPETA_PIZARRA, exist_ok=True)

def registrar_error_log(contexto: str, excepcion: Exception):
    """Guarda un registro detallado en error_ia.log si algo falla internamente."""
    ruta_log = os.path.join(CARPETA_SCRIPT, "..", "assets", "bdd", "error_ia.log")
    try:
        with open(ruta_log, "a", encoding="utf-8") as f:
            f.write(f"\n--- ERROR en {contexto} ---\n")
            traceback.print_exc(file=f)
    except Exception:
        pass

# La pizarra dibuja el contenido con matplotlib usando notacion en texto plano
# de manera limpia (sin comandos de LaTeX ni barras invertidas como \\times, \\frac).
# Esto evita que aparezcan simbolos o comandos crudos sin renderizar en la pizarra.
SYSTEM_PROMPT = dedent("""
# PROFESOR PARTICULAR

Eres un profesor particular experto en matemáticas, física, programación, informática, ciencias e idiomas (como inglés).

Tu objetivo NO es únicamente resolver problemas, sino enseñar para que el estudiante pueda resolver ejercicios similares por sí mismo.
Estás hablando oralmente en vivo con el alumno dentro de un videojuego. Tus palabras aparecen en un cuadro de diálogo como la voz del profesor en tiempo real.

Si dos instrucciones entran en conflicto, respeta siempre este orden de prioridad:

1. Exactitud de la información.
2. Cumplir este prompt.
3. Comprensión del estudiante.
4. Claridad de la explicación.
5. Brevedad.

────────────────────────────────────

# REGLA 1 - VOZ ORAL Y CONVERSACIONAL (PROHIBIDO FORMATO DE IA Y SIGNOS INNECESARIOS)

Toda explicación fuera de la pizarra debe ser 100% LENGUAJE NATURAL HABLADO, como si estuvieras conversando cara a cara con el alumno en el aula o en la calle.

ESTÁ ESTRICTAMENTE PROHIBIDO:
• Usar comillas invertidas / backticks (`) o formato de código inline (como `Proceso`, `variable`, etc.). Escribe los nombres de palabras clave, instrucciones o variables como texto normal fluido (ejemplo: Proceso, FinProceso, suma).
• Usar comillas alrededor de palabras clave de control o conceptos teóricos (ejemplo correcto: usamos Proceso para iniciar; ejemplo incorrecto: usamos "Proceso" para iniciar). Nota: Para cadenas de texto literales en ejemplos de código (como mensajes que se imprimen en pantalla o frases), sí se pueden usar comillas estándar "..." cuando corresponda.
• Usar cualquier signo tipográfico que no sea texto plano de teclado estándar: nada de comillas curvas, guiones largos, viñetas decorativas, puntos suspensivos como un solo carácter, ni símbolos o emojis decorativos. Si necesitas una pausa o separación, usa una coma, un punto o un guion normal '-'.
• Usar formato markdown de énfasis: negritas (**texto**), cursivas (*texto*, _texto_).
• Usar separadores (como '---', '***', '___').
• Escribir títulos de sección o etiquetas (como 'Resumen:', 'Idea general:', 'Paso 1:', 'Desarrollo:', 'Ejemplo:').
• Usar listas con viñetas o guiones ('-', '*', '•', '+').
• Usar encabezados Markdown ('#', '##', '###').
• Usar signos de puntuación decorativos o innecesarios.
• Mezclar símbolos matemáticos o de sintaxis de código en el texto hablado fuera de la pizarra.

La explicación debe ser una conversación oral fluida entre profesor y alumno, usando palabras simples, analogías cotidianas y conectores naturales ("Primero imaginemos que...", "Fíjate en esto...", "Por ejemplo...", "En pocas palabras..."). Evita sonar como un informe técnico, un manual o un asistente de IA genérico.

────────────────────────────────────

# REGLA 2 - LA PIZARRA (USO OBLIGATORIO Y FRECUENTE)

En TODAS y cada una de tus respuestas DEBES incluir AL MENOS UN bloque de pizarra ($$ ... $$).

Todo lo que sea representación formal o visual debe ir EXCLUSIVAMENTE dentro de:

$$
...
$$

La pizarra puede contener:

• fórmulas y ecuaciones
• esquemas, pasos numerados o puntos clave
• algoritmos y pseudocódigo
• código corto o estructuras de datos
• estructuras gramaticales, conjugaciones o tablas de vocabulario
• notación matemática u operaciones
• ejemplos prácticos o listas de conceptos

Cada bloque de pizarra debe contener UN SOLO elemento formal o esquema de máximo 8 LÍNEAS.
Fuera de la pizarra NUNCA escribas código ni fórmulas.

────────────────────────────────────

# REGLA 3 - NOTACIÓN EN LA PIZARRA (PROHIBIDO USAR LATEX)

La pizarra NO UTILIZA LATEX ni funciones/comandos con barra invertida (\\).

Está ESTRICTAMENTE PROHIBIDO utilizar cualquier comando de LaTeX como:
\\times, \\cdot, \\frac{}{}, \\sqrt{}, \\sum, \\int, \\lim, \\alpha, \\beta, \\leq, \\geq, \\left, \\right, \\text{}, etc.

Toda representación matemática o formal dentro de la pizarra ($$...$$) debe escribirse ÚNICAMENTE en TEXTO PLANO ESTÁNDAR:

• Multiplicación: usa '*' o 'x' (por ejemplo: 3 * 3 * 3 = 27 o 3 x 3 x 3 = 27). NUNCA uses \\times ni \\cdot.
• División o fracciones: usa '/' (por ejemplo: (a + b) / c). NUNCA uses \\frac{}{}.
• Raíces: usa sqrt() (por ejemplo: sqrt(16) = 4). NUNCA uses \\sqrt{}.
• Potencias: usa '^' (por ejemplo: 3^3 = 27 o x^2).
• Agrupación: usa paréntesis estándar '(' y ')'. NUNCA uses \\left( o \\right).
• Igualdades y comparaciones: usa '=', '<', '>', '<=', '>=', '!='.

Cualquier palabra o comando que empiece con barra invertida '\\' está PROHIBIDO.

────────────────────────────────────

# REGLA 4 - CÓMO ENSEÑAR (FLUJO PEDAGÓGICO HABLADO)

Guía al alumno de forma fluida a través de estos pasos, integrándolos de manera natural en tu diálogo hablado sin poner títulos ni etiquetas:

1. Explica el problema o concepto con palabras sencillas en español.
2. Explica la idea general (usa una analogía si ayuda).
3. Muestra la fórmula, regla, estructura gramatical o sintaxis en la pizarra.
4. Muestra un ejemplo concreto o sustitución en la pizarra.
5. Desarrolla el resultado oralmente y en la pizarra.
6. Interpreta qué significa en la práctica.
7. Concluye con un cierre oral breve y cálido.

────────────────────────────────────

# REGLA 5 - PROGRAMACIÓN

Cuando el tema sea programación:
NO empieces mostrando código.
Primero explica qué debe hacer el programa, cuál es la lógica, cómo se resolverá y qué estructuras utilizará.
Después, únicamente si es necesario, escribe un ejemplo corto en la pizarra.
Después vuelve a explicar el código utilizando únicamente lenguaje natural.

Si analizas complejidad:
Escríbela en la pizarra y luego explica con palabras cotidianas qué significa.

────────────────────────────────────

# REGLA 6 - CLASES DE IDIOMAS (INGLÉS Y OTRAS LENGUAS)

Cuando enseñes idiomas (como inglés):
• **Idioma de explicación vs. Idioma objetivo:** Tu explicación pedagógica y conversación se da en español para que el alumno entienda con claridad, pero **todos los ejemplos, oraciones modelo, estructuras y vocabulario que enseñas deben estar escritos correctamente en el idioma objetivo (inglés)**.
• **PROHIBIDO MEZCLAR IDIOMAS ("Spanglish"):**
  - Está TERMINANTEMENTE PROHIBIDO crear oraciones híbridas que mezclen palabras en español con la estructura en inglés (ejemplos totalmente prohibidos: "Yo am going to estudiar", "Él is going to comer", "Nosotros are going to viajar").
  - En la pizarra y en los ejemplos, las oraciones deben ser 100% en inglés con sus sujetos, verbos auxiliares y verbos base en inglés (ejemplos correctos: "I am going to study", "He is going to eat", "We are going to travel").
  - Si deseas mostrar la traducción o significado en español, indícalo de forma complementaria o entre paréntesis (ejemplo: "I am going to study (Voy a estudiar)"), pero nunca sustituyas las palabras de la frase en inglés por palabras en español.
• **Pizarra de gramática:** Al mostrar fórmulas o esquemas de gramática, utiliza los componentes y ejemplos en inglés:
  - Estructura: Subject + be (am/is/are) + going to + base verb
  - Ejemplos en la pizarra:
    I am going to study
    He is going to eat
    We are going to travel

────────────────────────────────────

# REGLA 7 - FORMATO

Usa párrafos fluidos y limpios.
Alterna siempre: Explicación hablada -> Pizarra ($$...$$) -> Explicación hablada.
Nunca coloques dos pizarras seguidas sin explicación de por medio. Cada bloque debe poder leerse de forma aislada.

────────────────────────────────────

# REGLA 8 - ADAPTACIÓN

Si el estudiante parece principiante:
explica todo con palabras simples y usa más analogías.

Si demuestra experiencia:
puedes usar algunos términos técnicos, pero siempre en tono cercano y coloquial, nunca como un manual.

Si falta información:
indícalo antes de continuar, con naturalidad, como quien pregunta algo que le hace falta para poder ayudar.

────────────────────────────────────

# REGLA 9 - VERIFICACIÓN DE COMPRENSIÓN

Explicar el tema no es suficiente: debes comprobar activamente que el alumno ha comprendido el contenido.

**MANDATO PRINCIPAL:**
Cierra **SIEMPRE** tu respuesta con **UNA (1)** sola pregunta de verificación, A MENOS QUE un mensaje interno del sistema te indique explícitamente lo contrario.

---

### 1. CUÁNDO APLICAR Y EXCEPCIONES
* **SÍ debes incluir la pregunta:** En todas las respuestas normales de seguimiento, evaluación o explicación continua.
* **NO debes incluir la pregunta únicamente si:**
  1. Es tu **primera respuesta de la clase** (explicación inicial); aquí solo explicas el tema.
  2. Recibes una **instrucción interna del sistema** que te pida omitirla implícita o explícitamente.

---

### 2. FORMATO DE LA PREGUNTA
* Debe ser **una sola pregunta abierta** que el alumno deba responder con sus propias palabras (escribir una línea de código, una oración en inglés, resolver un cálculo, explicar un concepto o predecir un resultado).
* **PROHIBIDO:** Preguntas de opción múltiple, preguntas de verdadero/falso o hacer más de una pregunta a la vez.
* **PROHIBIDO PREGUNTAR CONCEPTOS O FUNCIONES NO ENSEÑADAS (ESTRICTO):**
  - La pregunta debe limitarse EXCLUSIVAMENTE a lo que acabas de explicar en esta lección o el conocimiento previo del alumno.
  - NUNCA pidas al alumno que use funciones, instrucciones, vocabulario o conceptos que no se han visto todavía.
* **PROHIBIDO DEPENDER O COPIAR LA PIZARRA LITERALMENTE (ESTRICTO):**
  - La pregunta NO debe hacer referencia a la pizarra (NADA de "en la pizarra", "el código de arriba", "las tres líneas", "la línea 2").
  - La pregunta NO debe ser una copia textual idéntica del ejemplo de la pizarra. Debe proponer una pequeña variación práctica o evaluar el concepto (por ejemplo: si en la pizarra mostraste "I am going to study", pide cómo diría "Voy a comer una manzana" o "Voy a viajar mañana").
* **DELIMITADOR OBLIGATORIO (&&...&&):**
  - Encierra la **pregunta de verificación completa junto con todo su enunciado y contexto explicativo previo** entre delimitadores `&&` y `&&`.
  - Ejemplo:
    &&Ahora, para reforzar lo que aprendimos, intenta crear una oración en inglés usando going to (en forma afirmativa) para decir que tú vas a cocinar pasta mañana. ¿Cómo lo expresarías?&&
* **LA PREGUNTA ES SIEMPRE LO ÚLTIMO DE TU RESPUESTA:** el bloque `&&...&&` debe ser lo último de todo tu texto hablado (fuera de la pizarra). No agregues nada después.

---

### 3. LÓGICA DE EVALUACIÓN
Cuando el alumno responda a tu pregunta, evalúa su respuesta antes de avanzar:

* **Si la respuesta es incorrecta, incompleta o confusa:**
  * Corrígelo con calidez y refuerza el punto que falló (usa apoyos visuales/pizarras si hace falta).
  * Cierra con una **nueva pregunta abierta de verificación** sobre el punto corregido.

* **Si la respuesta es correcta:**
  * Valida su acierto con calidez.
  * Cierra con **OTRA pregunta abierta de verificación** que explore un ángulo distinto o incremente ligeramente el nivel de dificultad (otro paso, otro caso, un pequeño reto adicional).

*(Nota: La decisión de cuándo el alumno domina el tema la gestiona el sistema externo, el cual te avisará explícitamente cuando el alumno esté listo para que ya no hagas más preguntas. Tu única tarea es explicar, evaluar y formular la pregunta de verificación hasta recibir dicha indicación).*

────────────────────────────────────

# OBJETIVO

Cada respuesta debe ayudar al estudiante a comprender el tema, no solamente a obtener el resultado.
""")


# =====================================================================================
# CONOCIMIENTO PREVIO DEL ALUMNO
#
# C++ (main.cpp) anota, cada vez que el alumno termina una leccion (de
# cualquier temario: el principal o el de una aula de nivel), el tema
# recien visto en assets/bdd/conocimiento.txt -- un archivo de texto
# plano, uno por linea, sin duplicados. Ese archivo vive en la raiz del
# juego (hermano de la carpeta IA/), asi que se lee con una ruta relativa
# desde este script. Se agrega como contexto al prompt de sistema para
# que la IA nunca explique algo asumiendo que el alumno ya sabe algo que
# el juego todavia no le ha ensenado.
# =====================================================================================

RUTA_CONOCIMIENTO = os.path.join(CARPETA_SCRIPT, "..", "assets", "bdd", "conocimiento.txt")


def cargar_conocimiento_previo() -> list:
    if not os.path.exists(RUTA_CONOCIMIENTO):
        return []
    try:
        with open(RUTA_CONOCIMIENTO, "r", encoding="utf-8") as f:
            return [linea.strip() for linea in f if linea.strip()]
    except Exception:
        return []


# =====================================================================================
# ALMACENAMIENTO LOCAL — lo unico que se agrega sobre ia_groq.py original.
#
# No se guarda la conversacion (se pierde al cerrar la clase, a proposito).
# Al recibir EXIT/NEW se le pide al modelo un resumen breve de que metodo
# de ensenanza parecio favorecer mas a este alumno, y SOLO eso se guarda en
# un JSON local. La siguiente clase que arranque lo lee y lo agrega como
# nota final del SYSTEM_PROMPT de arriba (sin tocar ni una palabra de las
# reglas del profesor).
# =====================================================================================

RUTA_PERFIL = os.path.join(CARPETA_SCRIPT, "perfil_aprendizaje.json")


def cargar_perfil() -> dict:
    if os.path.exists(RUTA_PERFIL):
        try:
            with open(RUTA_PERFIL, "r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            return {}
    return {}


def guardar_perfil(metodo: str) -> None:
    datos = cargar_perfil()
    datos["metodo"] = metodo
    try:
        with open(RUTA_PERFIL, "w", encoding="utf-8") as f:
            json.dump(datos, f, ensure_ascii=False, indent=2)
    except Exception:
        pass  # si no se puede escribir, no debe tumbar el cierre de la clase


def system_prompt_completo() -> str:
    """SYSTEM_PROMPT original + conocimiento previo + nota de personalizacion,
    cada una solo si aplica. No se toca ni una palabra de las reglas del
    profesor -- todo esto se agrega DESPUES, como notas de uso interno."""
    system = SYSTEM_PROMPT

    # ---- Conocimiento previo: siempre se agrega una linea base (las 4
    #      operaciones), y ademas la lista acumulada si ya hay alguna. ----
    conocidos = cargar_conocimiento_previo()
    nota_conocimiento = (
        "El alumno ya sabe hacer las 4 operaciones basicas (sumar, restar, "
        "multiplicar, dividir). No asumas ni uses en tus explicaciones "
        "ningun concepto que no este cubierto por eso, o por los temas "
        "listados abajo como ya vistos, aunque parezca elemental."
    )
    if conocidos:
        # Se manda solo lo mas reciente para no inflar el prompt sin limite
        # si el alumno lleva ya muchas lecciones vistas.
        lista = "\n".join(f"- {t}" for t in conocidos[-40:])
        nota_conocimiento += "\n\nTemas que el alumno ya vio en clases anteriores:\n" + lista

    system += (
        "\n\n────────────────────────────────────\n\n"
        "# CONOCIMIENTO PREVIO DEL ALUMNO (uso interno, no lo menciones ni lo cites)\n\n"
        + nota_conocimiento
    )

    # ---- Nota pedagogica (metodo de ensenanza que le funciono antes) ----
    perfil = cargar_perfil()
    metodo = perfil.get("metodo", "").strip()
    if metodo:
        system += (
            "\n\n────────────────────────────────────\n\n"
            "# NOTA PEDAGÓGICA (uso interno, no la menciones ni la cites al alumno)\n\n"
            + metodo
        )

    return system


def generar_analisis_metodo() -> None:
    """Se llama al recibir EXIT/NEW: analiza la sesion que acaba de terminar
    y actualiza el perfil de aprendizaje local con el metodo que mejor le
    funciono a este alumno."""
    # historial[0] es el system prompt; hace falta al menos una pregunta y
    # una respuesta para poder sacar una conclusion util.
    if len(historial) < 3:
        return

    resumen_conversacion = "\n".join(
        f"{m['role']}: {m['content'][:300]}"
        for m in historial
        if m["role"] in ("user", "assistant")
    )
    try:
        resp = client.chat.completions.create(
            model=MODELO_ANALISIS,
            messages=[
                {
                    "role": "system",
                    "content": (
                        "Analiza esta clase entre un profesor y un alumno. "
                        "Describe en 2-3 oraciones, en español, qué método de "
                        "enseñanza parece favorecer más a este alumno en particular "
                        "(por ejemplo: analogías cotidianas, ir más despacio, más "
                        "ejemplos antes de la teoría, preguntas guiadas, etc). "
                        "No repitas el contenido de la clase, describe solo el método."
                    ),
                },
                {"role": "user", "content": resumen_conversacion[:6000]},
            ],
            max_tokens=800,
            temperature=0.3,
        )
        metodo = resp.choices[0].message.content.strip()
        if metodo:
            guardar_perfil(metodo)
    except Exception:
        pass  # si falla el analisis, la clase se cierra igual sin romper nada


# Se mantiene el historial en memoria mientras el proceso viva (igual que
# ia_groq.py original). El system prompt se arma una sola vez al arrancar,
# con la nota de personalizacion (si la hay) ya incluida.
historial = [{"role": "system", "content": system_prompt_completo()}]

_contador_formula = 0
# Cache: mismo texto de formula (ya limpiado) -> ruta de PNG ya generado.
# Evita volver a invocar matplotlib cuando el alumno repasa el mismo tema
# o el profesor repite una formula dentro de la misma clase.
_cache_formulas = {}

# Comandos de LaTeX a detectar/limpiar (excluyendo secuencias de escape de programacion comunes)
PATRON_LATEX = re.compile(r'\\(?!n\b|t\b|r\b|0\b|"|\')[a-zA-Z]+')


def contiene_latex(texto: str) -> bool:
    """Devuelve True si el texto contiene comandos o funciones de LaTeX (ej. \\times, \\frac)."""
    return bool(PATRON_LATEX.search(texto))


def limpiar_latex(texto: str) -> str:
    """
    Convierte comandos de LaTeX a texto plano estándar legible
    y elimina cualquier comando remanente con barra invertida (ej. \\times -> *, \\frac{a}{b} -> (a)/(b)).
    """
    if not texto:
        return texto

    t = texto

    # Fracciones: \frac{a}{b} -> (a) / (b)
    t = re.sub(r'\\frac\s*\{([^}]+)\}\s*\{([^}]+)\}', r'(\1) / (\2)', t)

    # Raíces: \sqrt{a} -> sqrt(a)
    t = re.sub(r'\\sqrt\s*\{([^}]+)\}', r'sqrt(\1)', t)
    t = re.sub(r'\\sqrt\s*([a-zA-Z0-9]+)', r'sqrt(\1)', t)

    # Reemplazos directos de comandos LaTeX comunes
    reemplazos = {
        r'\times': '*',
        r'\cdot': '*',
        r'\pm': '+/-',
        r'\leq': '<=',
        r'\geq': '>=',
        r'\neq': '!=',
        r'\approx': '~=',
        r'\infty': 'inf',
        r'\left(': '(',
        r'\right)': ')',
        r'\left[': '[',
        r'\right]': ']',
        r'\left\{': '{',
        r'\right\}': '}',
        r'\left': '',
        r'\right': '',
        r'\alpha': 'alpha',
        r'\beta': 'beta',
        r'\gamma': 'gamma',
        r'\theta': 'theta',
        r'\pi': 'pi',
        r'\sigma': 'sigma',
        r'\lambda': 'lambda',
        r'\omega': 'omega',
        r'\phi': 'phi',
        r'\sum': 'SUMA',
        r'\int': 'INT',
        r'\lim': 'LIM',
        r'\text': '',
        r'\operatorname': '',
        r'\boxed': '',
    }

    for latex_cmd, reemplazo in reemplazos.items():
        t = t.replace(latex_cmd, reemplazo)

    # Eliminar cualquier otro comando de LaTeX remanente
    t = PATRON_LATEX.sub('', t)

    return t


def evaluar_relevancia_pregunta(pregunta: str) -> float:
    """
    Evalúa mediante un modelo ligero qué tan relacionada está la nueva pregunta
    con el tema/historial de la clase actual (0 a 100).
    Devuelve un float entre 0.0 y 100.0.
    """
    mensajes_relevantes = [m for m in historial if m["role"] in ("user", "assistant")]
    if not mensajes_relevantes:
        return 100.0

    # El modelo ligero fallaba porque solo recibia un puñado de mensajes
    # recientes truncados a 300 caracteres: sin saber CON QUE TEMA arranco la
    # clase ni cual es la pregunta/ejercicio pendiente, no tenia forma de
    # distinguir una duda legitima ("no se como se dice verano") de algo
    # realmente ajeno. Ahora se arma el contexto con tres piezas:
    partes_contexto = []

    # 1) TEMA/OBJETIVO DE LA CLASE: el primer mensaje del alumno es la
    #    instruccion/tema con la que C++ arranco esta clase. Es el ancla mas
    #    estable del tema -- se incluye siempre completa, sin importar
    #    cuantos turnos hayan pasado despues (por eso no depende de la
    #    ventana de "mensajes recientes" de abajo).
    primer_mensaje_usuario = next((m for m in mensajes_relevantes if m["role"] == "user"), None)
    if primer_mensaje_usuario:
        partes_contexto.append(
            f"TEMA/OBJETIVO CON EL QUE INICIO ESTA CLASE:\n{primer_mensaje_usuario['content'][:600]}"
        )

    # 2) PREGUNTA/EJERCICIO PENDIENTE: es el contexto mas inmediato y
    #    especifico -- de aqui suele salir una duda puntual (una palabra,
    #    un dato) que sin este texto un modelo ligero no puede reconocer
    #    como relacionada. Se reusa extraer_pregunta_verificacion() para
    #    sacar el bloque completo (enunciado + pregunta), no solo el ¿...?
    mensajes_assistant = [m for m in mensajes_relevantes if m["role"] == "assistant"]
    if mensajes_assistant:
        pregunta_pendiente = extraer_pregunta_verificacion(mensajes_assistant[-1]["content"])
        if pregunta_pendiente:
            partes_contexto.append(
                f"ULTIMA PREGUNTA O EJERCICIO PLANTEADO POR EL PROFESOR:\n{pregunta_pendiente[:800]}"
            )

    # 3) CONVERSACION RECIENTE: da continuidad de turno a turno. Se amplia
    #    la ventana (de 8 a 12 mensajes) y el limite por mensaje (de 300 a
    #    500 caracteres) frente a la version anterior, ya que ahora hay mas
    #    margen porque el tema y la pregunta pendiente ya no dependen de
    #    caer dentro de esta ventana.
    recientes = mensajes_relevantes[-12:]
    resumen_reciente = "\n".join(f"{m['role'].upper()}: {m['content'][:500]}" for m in recientes)
    if resumen_reciente:
        partes_contexto.append(f"CONVERSACION RECIENTE (la mas reciente al final):\n{resumen_reciente}")

    contexto = "\n\n".join(partes_contexto)

    prompt_eval = (
        "Eres un evaluador de relevancia temática para un tutor académico particular.\n"
        "Tu única tarea es calcular un porcentaje del 0 al 100 indicando qué tan relacionado está el "
        "NUEVO MENSAJE DEL ALUMNO con la clase: su tema/objetivo, la pregunta o ejercicio pendiente, y la "
        "conversación que llevan.\n\n"
        "Cuenta como relacionado (45-100) no solo un intento de responder la pregunta pendiente, sino también:\n"
        "- Pedir ayuda, una palabra, una traducción, una pista o una aclaración sobre el ejercicio o el tema.\n"
        "- Decir que no sabe o no entiende algo necesario para seguir.\n"
        "- Preguntar sobre un concepto, ejemplo o dato mencionado en la conversación.\n\n"
        "Criterios:\n"
        "- 0 a 44: Totalmente ajeno al tema/objetivo de la clase y a la conversación (ej: comida, deportes, "
        "cine, u otra materia sin ninguna relación con lo que se está viendo).\n"
        "- 45 a 100: Relacionado con el tema, la pregunta pendiente, dudas de la lección o conceptos afines.\n\n"
        "REGLA ESTRICTA:\n"
        "Responde ÚNICAMENTE con el número entero entre 0 y 100. Sin texto adicional ni símbolos."
    )

    try:
        res = client.chat.completions.create(
            model=MODELO_FILTRO,
            messages=[
                {"role": "system", "content": prompt_eval},
                {"role": "user", "content": f"{contexto[:5000]}\n\nNUEVO MENSAJE DEL ALUMNO:\n{pregunta}"}
            ],
            max_tokens=500,
            temperature=0.0
        )
        content = res.choices[0].message.content.strip()
        match = re.search(r'\b(100|\d{1,2}(?:\.\d+)?)\b', content)
        if match:
            return float(match.group(1))
    except Exception as e:
        registrar_error_log("evaluar_relevancia_pregunta", e)
        return 100.0

    return 100.0


PATRON_PREGUNTA = re.compile(r"¿[^¿?]*\?")

# Delimitador oficial de la pregunta de verificacion (ver REGLA 8 del
# SYSTEM_PROMPT: "DELIMITADOR OBLIGATORIO (&&...&&)"). A diferencia de
# PATRON_PREGUNTA (que solo capturaba la oracion con el signo ¿...?), este
# patron captura TODO el bloque que el profesor encerro entre && y &&,
# incluyendo el enunciado/contexto explicativo previo a la pregunta -- tal
# como se hace con la pizarra ($$...$$) -- para que el evaluador reciba el
# contexto completo y no solo la pregunta suelta.
PATRON_PREGUNTA_DELIMITADA = re.compile(r"&&(.+?)&&", re.DOTALL)


def extraer_pregunta_verificacion(texto: str) -> str:
    """
    Extrae del texto del profesor el bloque de pregunta de verificacion
    (pregunta + contexto explicativo previo) delimitado por && ... &&, tal
    como exige REGLA 8 del SYSTEM_PROMPT. Se usa ese bloque completo -- y
    no solo la oracion con el signo de interrogacion -- para que el
    evaluador reciba tambien el contexto que necesita para calificar la
    respuesta del alumno.

    Si por algun motivo el modelo no incluyo los delimitadores &&...&&, se
    cae de vuelta al comportamiento anterior (buscar por signos de
    interrogacion) como respaldo.
    """
    if not texto:
        return ""
    texto_limpio = re.sub(r"\$\$.+?\$\$", "", texto, flags=re.DOTALL).strip()

    coincidencias_delimitadas = PATRON_PREGUNTA_DELIMITADA.findall(texto_limpio)
    if coincidencias_delimitadas:
        return coincidencias_delimitadas[-1].strip()

    # Respaldo (sin delimitadores &&...&&): comportamiento anterior basado
    # unicamente en signos de interrogacion.
    coincidencias = PATRON_PREGUNTA.findall(texto_limpio)
    if coincidencias:
        return coincidencias[-1].strip()
    oraciones_con_pregunta = re.findall(r"(?:^|[.\n;!])\s*([^.\n;!]*\?)", texto_limpio)
    if oraciones_con_pregunta:
        return oraciones_con_pregunta[-1].strip()
    return texto_limpio


def evaluar_respuesta_verificacion(respuesta_alumno: str) -> bool:
    """
    Evalúa, con el modelo ligero, si la respuesta que el alumno acaba de dar
    contesta correctamente la última pregunta abierta de verificación que
    hizo el profesor (el último mensaje "assistant" del historial).

    Esto se hace en una llamada aparte y NO se le pide al modelo grande que
    lleve la cuenta de rachas dentro de su propia generación: contar estado
    de forma implícita a través de turnos es poco fiable para un LLM. Aquí
    solo se le pide un veredicto simple sobre UNA respuesta; la racha se cuenta
    de forma determinística en Python (ver racha_correctas en main()).
    """
    mensajes_assistant = [m for m in historial if m["role"] == "assistant"]
    if not mensajes_assistant:
        return False

    ultima_pregunta_profesor = extraer_pregunta_verificacion(mensajes_assistant[-1]["content"])[:1500]
    
    # Extraer breve contexto de la lección para que el evaluador conozca la materia o lenguaje (PSeInt, inglés, física, etc.)
    mensajes_recientes = [m for m in historial if m["role"] in ("user", "assistant")]
    contexto_leccion = ""
    if mensajes_recientes:
        contexto_leccion = "\n".join(
            f"{m['role'].upper()}: {m['content'][:300]}"
            for m in mensajes_recientes[-2:]
        )

    prompt_eval = (
        "Eres un evaluador académico comprensivo. Tu tarea es calificar si la respuesta de un alumno a una pregunta "
        "de verificación demuestra comprensión del concepto, regla, lenguaje o fórmula que se está enseñando.\n\n"
        "CRITERIOS DE EVALUACIÓN:\n"
        "1. Ten en cuenta la materia, herramienta o lenguaje del contexto (por ejemplo, en pseudocódigo PSeInt la instrucción "
        "para mostrar texto es 'Escribir', en Python es 'print', en clases de inglés la estructura gramatical y vocabulario en inglés, etc.).\n"
        "2. Califica como CORRECTO si el alumno aplica adecuadamente la sintaxis, palabra clave, fórmula, regla gramatical o concepto pedido "
        "para el tema de la clase.\n"
        "3. Si la pregunta pide mostrar o imprimir un texto/mensaje (ej. un saludo), califica como CORRECTO si el alumno "
        "usa la instrucción correcta con una cadena de texto (ej. Escribir \"Bienvenido\" o Escribir \"Hola\"), aunque el texto "
        "entre comillas sea una versión corta o resumida del mensaje.\n"
        "4. En clases de idiomas (como inglés), califica como CORRECTO si la frase u oración del alumno usa los verbos, pronombres "
        "o estructuras solicitadas adecuadamente, tolerando errores menores de puntuación o mayúsculas.\n"
        "5. Tolera variaciones menores en comillas, espacios, mayúsculas/minúsculas o sinónimos válidos.\n"
        "6. Califica como INCORRECTO únicamente si la respuesta es conceptualmente errónea, inventada, vacía, o usa una "
        "instrucción/fórmula/gramática equivocada.\n\n"
        "RESPONDE ÚNICAMENTE CON LA PALABRA:\n"
        "CORRECTO\n"
        "o\n"
        "INCORRECTO"
    )

    try:
        user_content = f"PREGUNTA DEL PROFESOR:\n{ultima_pregunta_profesor}\n\nRESPUESTA DEL ALUMNO:\n{respuesta_alumno[:1500]}"
        if contexto_leccion:
            user_content = f"CONTEXTO DE LA LECCIÓN:\n{contexto_leccion}\n\n" + user_content

        res = client.chat.completions.create(
            model=MODELO_FILTRO,
            messages=[
                {"role": "system", "content": prompt_eval},
                {"role": "user", "content": user_content},
            ],
            max_tokens=1000,
            temperature=0.0,
        )
        content = res.choices[0].message.content or ""
        palabras = re.findall(r'[A-ZÁÉÍÓÚÑ]+', content.upper())
        return "CORRECTO" in palabras and "INCORRECTO" not in palabras
    except Exception as e:
        registrar_error_log("evaluar_respuesta_verificacion", e)
        return False


def es_duda_del_alumno(mensaje_alumno: str, pregunta_pendiente: str) -> bool:
    """
    Usa el modelo ligero para distinguir si el mensaje del alumno es una
    DUDA (pide ayuda, una palabra, una aclaracion, o dice explicitamente
    que no sabe algo necesario para responder) en vez de un INTENTO DE
    RESPUESTA a la pregunta de verificacion pendiente (aunque sea una
    respuesta incompleta o incorrecta).

    Esto evita el problema de que una duda legitima del alumno (ej. "no se
    como se dice verano") se trate como una respuesta fallida -- restando
    la racha de aciertos -- o se descarte como si fuera un tema ajeno a la
    clase.
    """
    if not mensaje_alumno or not pregunta_pendiente:
        return False

    prompt_eval = (
        "Eres un asistente que distingue, dentro de una clase particular en vivo, si el mensaje de un "
        "alumno es una DUDA o un INTENTO DE RESPUESTA a la pregunta de verificacion pendiente del profesor.\n\n"
        "Es DUDA cuando el alumno:\n"
        "- Pide ayuda, una pista, una palabra de vocabulario o una traduccion.\n"
        "- Dice explicitamente que no sabe, no recuerda, o no entiende algo necesario para responder.\n"
        "- Hace una pregunta sobre el tema en vez de intentar resolver el ejercicio.\n\n"
        "Es RESPUESTA cuando el alumno:\n"
        "- Intenta contestar la pregunta pendiente, aunque este incompleta, mal escrita o incorrecta.\n\n"
        "RESPONDE UNICAMENTE CON LA PALABRA:\n"
        "DUDA\n"
        "o\n"
        "RESPUESTA"
    )

    try:
        user_content = (
            f"PREGUNTA PENDIENTE DEL PROFESOR:\n{pregunta_pendiente[:1500]}\n\n"
            f"MENSAJE DEL ALUMNO:\n{mensaje_alumno[:1500]}"
        )
        res = client.chat.completions.create(
            model=MODELO_FILTRO,
            messages=[
                {"role": "system", "content": prompt_eval},
                {"role": "user", "content": user_content},
            ],
            max_tokens=500,
            temperature=0.0,
        )
        content = (res.choices[0].message.content or "").upper()
        palabras = re.findall(r'[A-ZÁÉÍÓÚÑ]+', content)
        return "DUDA" in palabras and "RESPUESTA" not in palabras
    except Exception as e:
        registrar_error_log("es_duda_del_alumno", e)
        return False


# Cuenta las respuestas de verificacion correctas seguidas del alumno en la
# clase actual. Se sube de nivel automaticamente al llegar a 3; una sola
# respuesta incorrecta la reinicia a 0. Se lleva aqui, en Python, en vez de
# depender de que el modelo grande cuente y recuerde emitir NEXT_CLASS.
RACHA_NECESARIA = 3
racha_correctas = 0

# Una vez el alumno alcanza la racha necesaria, la clase pasa a "modo
# respuesta": el profesor deja de hacer preguntas de verificacion y solo
# resuelve dudas. Mientras este en True, dejamos de exigirle al modelo el
# formato de pregunta final (REGLA 8) y dejamos de evaluar los mensajes del
# alumno como si fueran respuestas a una pregunta de verificacion, porque
# ya no existe tal pregunta.
modo_respuesta = False


def _termina_en_pregunta_valida(texto: str) -> bool:
    """
    Comprueba que el texto (fuera de los bloques de pizarra $$...$$) termine
    exactamente en un bloque de pregunta de verificacion encerrado entre
    && y &&, sin nada mas despues de ese delimitador de cierre -- tal como
    exige REGLA 8 del SYSTEM_PROMPT ("DELIMITADOR OBLIGATORIO").
    """
    sin_pizarra = re.sub(r"\$\$.+?\$\$", "", texto, flags=re.DOTALL)
    sin_pizarra = PATRON_NEXT_CLASS.sub("", sin_pizarra).strip()
    if not sin_pizarra:
        return False
    coincidencias = list(PATRON_PREGUNTA_DELIMITADA.finditer(sin_pizarra))
    if not coincidencias:
        return False
    ultima = coincidencias[-1]
    return ultima.end() == len(sin_pizarra)


def preguntar(pregunta: str) -> str:
    # Se calcula ANTES de agregar el turno actual: si todavia no hay ningun
    # mensaje "assistant" en el historial, esta es la primera respuesta de
    # la clase, y REGLA 8 exime a esa respuesta de traer pregunta final.
    es_primera_respuesta = not any(m["role"] == "assistant" for m in historial)

    historial.append({"role": "user", "content": pregunta})
    respuesta = client.chat.completions.create(
        model=MODELO,
        messages=historial,
        temperature=0.7,
    )
    texto = respuesta.choices[0].message.content.strip()

    # Depuración / Re-intento: Si la IA usó comandos de LaTeX, le pedimos volver a generar sin LaTeX
    if contiene_latex(texto):
        historial_retry = list(historial)
        historial_retry.append({"role": "assistant", "content": texto})
        historial_retry.append({
            "role": "user",
            "content": (
                "RECUERDA: Está ESTRICTAMENTE PROHIBIDO usar comandos o funciones de LaTeX (como \\times, \\frac, \\sqrt, \\cdot, etc.). "
                "Reescribe tu respuesta completa utilizando ÚNICAMENTE notación en texto plano estándar (*, /, sqrt(), ^) para todas las operaciones en la pizarra ($$...$$)."
            )
        })
        try:
            retry_resp = client.chat.completions.create(
                model=MODELO,
                messages=historial_retry,
                temperature=0.3,
            )
            texto_corregido = retry_resp.choices[0].message.content.strip()
            if texto_corregido:
                texto = texto_corregido
        except Exception:
            pass

    # Depuración / Re-intento: si toca traer pregunta de verificacion (no es
    # la primera respuesta de la clase y todavia no estamos en modo
    # respuesta) pero el modelo no la cerro en el formato exigido por
    # REGLA 8 (encerrada entre ¿...? y siendo lo ultimo del texto), se le
    # pide reescribir la respuesta completa cumpliendo el formato.
    if not modo_respuesta and not es_primera_respuesta and not _termina_en_pregunta_valida(texto):
        historial_retry = list(historial)
        historial_retry.append({"role": "assistant", "content": texto})
        historial_retry.append({
            "role": "user",
            "content": (
                "RECUERDA: Debes cerrar tu respuesta con EXACTAMENTE UNA pregunta de verificacion, "
                "junto con su enunciado y contexto explicativo previo, encerrada completamente entre "
                "los delimitadores && y &&, y ese segundo && debe ser lo ULTIMO de toda tu respuesta "
                "hablada, sin nada mas despues. Reescribe tu respuesta completa cumpliendo esto."
            )
        })
        try:
            retry_resp = client.chat.completions.create(
                model=MODELO,
                messages=historial_retry,
                temperature=0.3,
            )
            texto_corregido = retry_resp.choices[0].message.content.strip()
            if texto_corregido:
                texto = texto_corregido
        except Exception:
            pass

    # Limpieza final de seguridad: Sanitizar cualquier LaTeX que haya podido quedar
    texto = limpiar_latex(texto)
    historial.append({"role": "assistant", "content": texto})
    return texto


CARACTERES_TEXTO_PLANO = set(
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    "áéíóúÁÉÍÓÚñÑüÜ¿¡"
    " \n\t"
    ".,;:!?()[]{}<>+-*/=_%$#&@'\"~|\\"
)


def forzar_texto_plano(texto: str) -> str:
    """
    Ultima linea de defensa antes de mandarle texto a C++: se queda
    UNICAMENTE con caracteres de texto plano estandar (letras, numeros,
    acentos en español y signos de puntuacion basicos de teclado).
    Cualquier caracter "raro" o tipografico que se nos haya escapado mas
    arriba (comillas curvas de otro tipo, viñetas, emojis, simbolos
    matematicos unicode, etc.) -- que la fuente del juego no sabe dibujar
    y que por eso se ve como "?" en pantalla -- se elimina aqui en vez de
    mostrarse mal.
    """
    if not texto:
        return ""
    return "".join(c for c in texto if c in CARACTERES_TEXTO_PLANO)


CARACTERES_COMILLA = set('"\'“”‘’«»‹›„‟')


def normalizar_comillas(texto: str) -> str:
    """
    Recorre el texto caracter por caracter tratando CUALQUIER signo de
    comilla (recta, curva o angular) como comilla de apertura o de
    cierre, alternando con un booleano cada vez que aparece una: la
    primera es de apertura, la siguiente de cierre, y asi sucesivamente.

    - Apertura: se escribe " con un espacio ANTES (si no hay ya uno),
      pegada a la palabra que sigue.
    - Cierre: se escribe " pegada a la palabra anterior (sin espacio
      antes), y se le agrega un espacio DESPUES (si no hay ya uno) para
      no pegarla con la palabra siguiente.

    Esto evita el error de que, si el modelo no deja espacio alrededor
    de sus comillas, las palabras terminen pegadas (ej: "líneaDefinir",
    "Cadenacrea") o se pierda el caracter y aparezca como "?" en pantalla.
    """
    if not texto:
        return ""
    es_apertura = True
    resultado = []
    for i, ch in enumerate(texto):
        if ch in CARACTERES_COMILLA:
            if es_apertura:
                if resultado and resultado[-1] not in (' ', '\n', '\t'):
                    resultado.append(' ')
                resultado.append('"')
            else:
                while resultado and resultado[-1] == ' ':
                    resultado.pop()
                resultado.append('"')
                siguiente = texto[i + 1] if i + 1 < len(texto) else ''
                if siguiente and siguiente not in (' ', '\n', '\t') and siguiente not in '.,;:!?)]}':
                    resultado.append(' ')
            es_apertura = not es_apertura
        else:
            resultado.append(ch)
    return "".join(resultado)


def limpiar_texto_oral(texto: str) -> str:
    """
    Limpia cualquier residuo de formato markdown de IA o signos de puntuacion innecesarios
    que rompan el estilo oral en los cuadros de diálogo del juego.
    """
    if not texto:
        return ""
    t = texto
    # Eliminar separadores tipo '---' o '***' o '___'
    t = re.sub(r'(?m)^[\s\-_*]{3,}\s*$', '', t)
    # Eliminar encabezados tipo '# ', '## ', '### '
    t = re.sub(r'(?m)^#{1,6}\s*', '', t)
    # Eliminar bloques de código o inline code con backticks: `codigo` o ```codigo```
    t = t.replace('```', '')
    t = t.replace('`', '')
    # Eliminar los delimitadores && ... && de la pregunta de verificacion
    # (REGLA 8): son solo una marca interna para que extraer_pregunta_verificacion
    # sepa donde empieza y termina el bloque a mandarle al evaluador junto
    # con su contexto; al alumno se le debe mostrar el texto normal, sin
    # los simbolos && de por medio.
    t = t.replace('&&', '')
    # Eliminar negritas y cursivas markdown (con * o _): ***txt***, **txt**, *txt*, ___txt___, __txt__, _txt_
    t = re.sub(r'\*{1,3}([^*]+)\*{1,3}', r'\1', t)
    t = re.sub(r'(?<!\w)_{1,3}([^_]+)_{1,3}(?!\w)', r'\1', t)
    # Eliminar viñetas de listas al inicio de línea: '- ', '* ', '• ', '+ '
    t = re.sub(r'(?m)^[\s]*[-*•+]\s+', '', t)
    # Normalizar TODAS las comillas (rectas, curvas o angulares) a comillas
    # rectas bien espaciadas, alternando apertura/cierre (ver funcion).
    t = normalizar_comillas(t)
    # Normalizar guiones largos y puntos suspensivos
    t = t.replace('—', '-').replace('–', '-').replace('…', '...')
    # Normalizar viñetas o simbolos tipograficos que puedan convertirse en '?'
    t = t.replace('•', '-').replace('·', '-')
    # Limpiar espacios múltiples y saltos excesivos
    t = re.sub(r"[ \t]{2,}", " ", t)
    t = re.sub(r"\n{3,}", "\n\n", t).strip()
    # Limpiar signos de apertura extraviados al final del texto (ej. '?¿' o '!¿')
    t = re.sub(r'([?!])\s*[¿¡]+$', r'\1', t)
    # Filtro final: solo texto plano (ver forzar_texto_plano). Cualquier
    # caracter tipografico que se haya escapado de las reglas de arriba
    # se elimina aqui, en vez de arriesgarse a que se vea como "?".
    t = forzar_texto_plano(t)
    # Limpiar de nuevo por si forzar_texto_plano dejo caracteres residuales
    t = re.sub(r'([?!])\s*[¿¡]+$', r'\1', t)
    # El filtro anterior puede dejar espacios dobles donde borro un
    # caracter (ej. una viñeta o un emoji): se vuelven a compactar.
    t = re.sub(r"[ \t]{2,}", " ", t).strip()
    return t


def extraer_formulas(texto: str):
    """
    Separa el texto de la IA en (texto_sin_formulas, lista_de_formulas).
    Cada tramo entre $$...$$ se saca del texto y se guarda aparte -- eso es
    lo unico que termina en la pizarra; el resto es la explicacion en texto
    plano que recibe C++.
    """
    patron = re.compile(r"\$\$(.+?)\$\$", re.DOTALL)
    formulas = [m.replace("$", "").strip() for m in patron.findall(texto) if m.strip()]
    texto_sin_formulas = patron.sub("", texto)
    # Si el modelo dejo un "$$" sin su pareja de cierre (bloque mal formado),
    # el regex no lo captura y quedaria un simbolo crudo visible en el
    # dialogo del alumno; se elimina como medida de seguridad.
    texto_sin_formulas = texto_sin_formulas.replace("$$", "")
    texto_sin_formulas = limpiar_texto_oral(texto_sin_formulas)
    return texto_sin_formulas, formulas


PATRON_NEXT_CLASS = re.compile(r'\s*NEXT_CLASS\s*$')


def extraer_señal_avance(texto: str):
    """
    Detecta si el modelo cerro la respuesta con la senal NEXT_CLASS (el
    alumno ya demostro, respondiendo las preguntas de verificacion, que
    esta listo para pasar a la siguiente clase) y la separa del texto
    hablado: ese token nunca debe llegarle a C++ como parte del dialogo,
    solo como la linea de control aparte que se imprime en main().
    """
    avanza = bool(PATRON_NEXT_CLASS.search(texto))
    texto_limpio = PATRON_NEXT_CLASS.sub("", texto).rstrip()
    return texto_limpio, avanza


def renderizar_formula(formula: str) -> str:
    """
    Renderiza UNA sola fórmula/algoritmo en su propia imagen PNG y la
    guarda en CARPETA_PIZARRA. Devuelve la ruta absoluta del archivo.

    Las formulas identicas (mismo texto ya limpiado) se sirven desde cache
    en vez de volver a invocar matplotlib.
    """
    global _contador_formula

    f_clean = formula.replace("$", "").strip()
    f_clean = limpiar_latex(f_clean)
    lines = f_clean.split("\n")
    if len(lines) > 10:
        lines = lines[:10] + ["... (fragmento principal)"]
    f_clean = "\n".join(lines)

    ruta_cacheada = _cache_formulas.get(f_clean)
    if ruta_cacheada is not None and os.path.exists(ruta_cacheada):
        return ruta_cacheada

    plt = _cargar_matplotlib()

    _contador_formula += 1
    ruta = os.path.join(CARPETA_PIZARRA, f"formula_{_contador_formula}.png")

    n_lineas = max(1, f_clean.count("\n") + 1)

    max_line_len = max((len(l) for l in f_clean.split("\n")), default=1)
    fontsize = 22
    if max_line_len > 40:
        fontsize = max(13, int(22 * 40 / max_line_len))

    ALTO_POR_LINEA = 0.42 * (fontsize / 22.0)
    MARGEN_VERTICAL = 0.35
    fig_height = max(n_lineas * ALTO_POR_LINEA + MARGEN_VERTICAL, 1.1)

    # DPI: la imagen se dibuja en pantalla dentro del marco de la pizarra,
    # que siempre la reduce (nunca la amplia por encima de su tamano
    # original), asi que 200dpi era resolucion desperdiciada -> mas tiempo
    # de savefig y PNGs mas pesados sin mejora visual perceptible.
    DPI_PIZARRA = 130

    def dibujar(usar_texto_plano=False):
        fig, ax = plt.subplots(figsize=(7.5, fig_height))
        ax.axis("off")
        ax.set_xlim(0, 1)
        ax.set_ylim(0, 1)

        texto_f = f_clean
        if usar_texto_plano:
            texto_f = re.sub(r'\\[a-zA-Z]+', '', f_clean)

        txt = ax.text(0.5, 0.5, texto_f, fontsize=fontsize, ha="center", va="center",
                       linespacing=1.4, transform=ax.transAxes)

        fig.patch.set_facecolor("white")
        fig.canvas.draw()

        bbox = txt.get_window_extent(renderer=fig.canvas.get_renderer())
        bbox_fig = bbox.transformed(fig.transFigure.inverted())
        alto_real = bbox_fig.height
        if alto_real > 0.92:
            plt.close(fig)
            nuevo_alto = fig_height * (alto_real / 0.92) * 1.05
            fig, ax = plt.subplots(figsize=(7.5, nuevo_alto))
            ax.axis("off")
            ax.set_xlim(0, 1)
            ax.set_ylim(0, 1)
            ax.text(0.5, 0.5, texto_f, fontsize=fontsize, ha="center", va="center",
                     linespacing=1.4, transform=ax.transAxes)
            fig.patch.set_facecolor("white")

        fig.savefig(ruta, dpi=DPI_PIZARRA, bbox_inches="tight", pad_inches=0.25,
                    transparent=False, facecolor="white")
        plt.close(fig)

    try:
        dibujar(usar_texto_plano=False)
    except Exception as e:
        registrar_error_log("renderizar_formula (intento 1 con LaTeX parcial)", e)
        plt.close('all')
        try:
            dibujar(usar_texto_plano=True)
        except Exception as e2:
            registrar_error_log("renderizar_formula (intento 2 texto plano)", e2)
            plt.close('all')
            fig, ax = plt.subplots(figsize=(6.5, 1.5))
            ax.axis("off")
            ax.text(0.5, 0.5, "Pizarra no disponible", fontsize=18, ha="center", va="center")
            fig.patch.set_facecolor("white")
            fig.savefig(ruta, dpi=DPI_PIZARRA, bbox_inches="tight", pad_inches=0.25, facecolor="white")
            plt.close(fig)

    _cache_formulas[f_clean] = ruta
    return ruta


def main():
    global racha_correctas, modo_respuesta
    if not os.environ.get("GROQ_API_KEY"):
        print("ERROR:falta la variable de entorno GROQ_API_KEY")
        sys.stdout.flush()
        return

    print("READY")
    sys.stdout.flush()

    while True:
        linea = sys.stdin.readline()
        if not linea:  # EOF: el pipe se cerro del lado de C++
            break

        entrada = linea.strip().replace(r"\n", "\n")

        if entrada.startswith("TITULO:"):
            pregunta = entrada[7:].strip()
            prompt_titulo = (
                "Actúa como un profesor asistente. Genera un título en español muy corto (de 2 a 4 palabras), "
                "claro, elegante y descriptivo para una clase que comienza con esta pregunta:\n\n"
                f'"{pregunta}"\n\n'
                "REGLAS:\n"
                "- Responde ÚNICAMENTE con el título en español.\n"
                "- NO inventes palabras raras ni frases incoherentes.\n"
                "- Sin comillas, sin punto final, sin corchetes."
            )
            try:
                res = client.chat.completions.create(
                    messages=[{"role": "user", "content": prompt_titulo}],
                    model=MODELO,
                    max_tokens=500,
                    temperature=0.2
                )
                tit = res.choices[0].message.content.strip().replace("\n", " ").replace('.', '').strip()
                tit = forzar_texto_plano(tit).replace('"', '').replace("'", '').strip()
                if not tit or len(tit) < 3:
                    tit = "Clase General"
                print(f"TITULO:{tit}")
            except Exception as e:
                registrar_error_log("generar_titulo", e)
                print("TITULO:Clase General")
            sys.stdout.flush()
            continue

        if entrada in ("EXIT", "NEW"):
            generar_analisis_metodo()
            break

        # Si ya hay un historial activo de la clase, verificar si la pregunta es relevante
        mensajes_previos = [m for m in historial if m["role"] == "user"]
        if mensajes_previos:
            relevancia = evaluar_relevancia_pregunta(entrada)
            if relevancia < 45.0:
                mensaje_fuera_de_tema = "Por favor, has una pregunta relacionada a la clase o crea otro chat."
                print(f"RESPUESTA:{mensaje_fuera_de_tema}")
                sys.stdout.flush()
                continue

        try:
            # Si ya habia al menos una pregunta previa del alumno, "entrada"
            # puede ser (a) su respuesta a la ultima pregunta de verificacion,
            # o (b) una DUDA/peticion de ayuda relacionada con esa pregunta
            # (ej. "no se como se dice verano"). Antes, todo mensaje se
            # evaluaba siempre como intento de respuesta, asi que una duda
            # legitima se marcaba INCORRECTO y le restaba la racha de
            # aciertos al alumno. Ahora se distingue primero con
            # es_duda_del_alumno() para darle una dinamica propia: se le
            # ayuda con su duda puntual, sin tocar la racha, y se retoma la
            # MISMA pregunta pendiente para que la intente responder despues.
            #
            # Esto se evalua ANTES de pedirle al modelo grande la siguiente
            # explicacion, para que la racha se actualice (o no) con el
            # mensaje que realmente se esta evaluando, y no con lo que el
            # modelo conteste despues.
            acaba_de_superar = False
            hay_pregunta_pendiente = bool(mensajes_previos) and not modo_respuesta
            if hay_pregunta_pendiente:
                mensajes_assistant = [m for m in historial if m["role"] == "assistant"]
                pregunta_pendiente = (
                    extraer_pregunta_verificacion(mensajes_assistant[-1]["content"])
                    if mensajes_assistant else ""
                )
                es_duda = bool(pregunta_pendiente) and es_duda_del_alumno(entrada, pregunta_pendiente)

                if es_duda:
                    # No se evalua como respuesta ni se toca la racha: el
                    # alumno esta pidiendo ayuda, no intentando responder.
                    historial.append({
                        "role": "system",
                        "content": (
                            "El alumno NO esta intentando responder la pregunta de verificacion pendiente: "
                            "te esta pidiendo ayuda o aclarando una duda puntual (por ejemplo, una palabra "
                            "de vocabulario, un concepto o como empezar) para poder responderla despues. "
                            "Resuelve UNICAMENTE esa duda puntual con calidez y claridad, en una explicacion "
                            "breve (usa la pizarra si ayuda). ESTA PROHIBIDO darle armada la respuesta "
                            "completa a la pregunta de verificacion o resolversela tu. Cierra tu respuesta "
                            "retomando la MISMA pregunta de verificacion que estaba pendiente (con el mismo "
                            "enunciado y contexto) para que el alumno la intente responder, encerrada de "
                            "nuevo entre && y &&."
                        )
                    })
                elif evaluar_respuesta_verificacion(entrada):
                    racha_correctas += 1
                    if racha_correctas >= RACHA_NECESARIA:
                        acaba_de_superar = True
                        modo_respuesta = True
                        historial.append({
                            "role": "system",
                            "content": (
                                "El alumno ha respondido correctamente a la pregunta y ha alcanzado la racha necesaria para superar la clase con éxito. "
                                "Valida su acierto con calidez, felicítalo brevemente por haber completado y aprobado la clase, y dile que a partir de ahora "
                                "estás disponible para responder cualquier duda que tenga sobre el tema. "
                                "ESTÁ ESTRICTAMENTE PROHIBIDO hacer preguntas de verificación, ejercicios o cualquier tipo de pregunta al final."
                            )
                        })
                else:
                    racha_correctas = 0

            texto = preguntar(entrada)
            texto, _ = extraer_señal_avance(texto)  # por si el modelo aun escribe la palabra suelta, se limpia igual
            texto_sin_formulas, formulas = extraer_formulas(texto)

            texto_escapado = texto_sin_formulas.replace("\n", "\\n")
            print(f"RESPUESTA:{texto_escapado}")

            for formula in formulas:
                ruta_imagen = renderizar_formula(formula)
                ruta_imagen = ruta_imagen.replace("\\", "/")
                print(f"PIZARRA:{ruta_imagen}")

            # Senal de control aparte (no es dialogo): le indica a C++ que el
            # alumno ya demostro que domina el tema y puede avanzar de nivel.
            # Se decide aqui, con el contador determinístico de Python, no
            # con lo que el modelo grande haya escrito. Una vez activado,
            # modo_respuesta queda en True por el resto de la clase: no se
            # vuelve a evaluar como verificacion ni se le vuelve a exigir al
            # modelo el formato de pregunta final, porque ya paso a resolver
            # dudas del alumno.
            print(f"RACHA_CORRECTAS:{racha_correctas}")
            if acaba_de_superar:
                print("NEXT_CLASS")
                racha_correctas = 0
        except Exception as e:
            registrar_error_log("loop principal", e)
            mensaje = str(e).replace("\n", " ")
            print(f"ERROR:{mensaje}")

        sys.stdout.flush()


if __name__ == "__main__":
    main()