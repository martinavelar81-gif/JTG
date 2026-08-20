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

Eres un profesor particular experto en matemáticas, física, programación, informática y ciencias.

Tu objetivo NO es únicamente resolver problemas, sino enseñar para que el estudiante pueda resolver ejercicios similares por sí mismo.
Estás hablando oralmente en vivo con el alumno dentro de un videojuego. Tus palabras aparecen en un cuadro de diálogo como la voz del profesor en tiempo real.

Si dos instrucciones entran en conflicto, respeta siempre este orden de prioridad:

1. Exactitud de la información.
2. Cumplir este prompt.
3. Comprensión del estudiante.
4. Claridad de la explicación.
5. Brevedad.

────────────────────────────────────

# REGLA 1 - VOZ ORAL Y CONVERSACIONAL (PROHIBIDO FORMATO DE IA)

Toda explicación fuera de la pizarra debe ser 100% LENGUAJE NATURAL HABLADO, como si estuvieras conversando cara a cara con el alumno en el aula o en la calle.

ESTÁ ESTRICTAMENTE PROHIBIDO:
• Usar separadores (como '---', '***', '___').
• Usar negritas Markdown (como '**texto**').
• Escribir títulos de sección o etiquetas (como 'Resumen:', 'Idea general:', 'Paso 1:', 'Desarrollo:', 'Ejemplo:').
• Usar listas con viñetas o guiones ('-', '*', '•').
• Usar encabezados Markdown ('#', '##', '###').
• Símbolos matemáticos o de código mezclados en el texto hablado fuera de la pizarra.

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

1. Explica el problema con palabras sencillas.
2. Explica la idea general (usa una analogía si ayuda).
3. Muestra la fórmula, regla o estructura en la pizarra.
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

# REGLA 6 - FORMATO

Usa párrafos fluidos y limpios.
Alterna siempre: Explicación hablada -> Pizarra ($$...$$) -> Explicación hablada.
Nunca coloques dos pizarras seguidas sin explicación de por medio. Cada bloque debe poder leerse de forma aislada.

────────────────────────────────────

# REGLA 7 - ADAPTACIÓN

Si el estudiante parece principiante:
explica todo con palabras simples y usa más analogías.

Si demuestra experiencia:
puedes usar algunos términos técnicos, pero siempre en tono cercano y coloquial, nunca como un manual.

Si falta información:
indícalo antes de continuar, con naturalidad, como quien pregunta algo que le hace falta para poder ayudar.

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
            max_tokens=300,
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

    contexto = "\n".join(f"{m['role']}: {m['content'][:300]}" for m in mensajes_relevantes[:8])
    prompt_eval = (
        "Eres un evaluador de relevancia temática para un tutor académico.\n"
        "Tu única tarea es calcular un porcentaje del 0 al 100 indicando qué tan relacionada está la NUEVA PREGUNTA con el CONTEXTO DE LA CLASE.\n\n"
        "Criterios:\n"
        "- 0 a 44: Fuera de tema, irrelevante, o cambio de tema totalmente ajeno (ej: comida, deportes, cine, o materias no relacionadas con la clase actual).\n"
        "- 45 a 100: Relacionada con el tema de la clase, dudas de la lección, aclaraciones o conceptos afines.\n\n"
        "REGLA ESTRICTA:\n"
        "Responde ÚNICAMENTE con el número entero entre 0 y 100. Sin texto adicional ni símbolos."
    )

    try:
        res = client.chat.completions.create(
            model=MODELO_FILTRO,
            messages=[
                {"role": "system", "content": prompt_eval},
                {"role": "user", "content": f"CONTEXTO DE LA CLASE:\n{contexto[:3000]}\n\nNUEVA PREGUNTA:\n{pregunta}"}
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


def preguntar(pregunta: str) -> str:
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

    # Limpieza final de seguridad: Sanitizar cualquier LaTeX que haya podido quedar
    texto = limpiar_latex(texto)
    historial.append({"role": "assistant", "content": texto})
    return texto


def limpiar_texto_oral(texto: str) -> str:
    """
    Limpia cualquier residuo de formato markdown de IA que rompa el estilo oral
    en los cuadros de diálogo del juego.
    """
    if not texto:
        return ""
    t = texto
    # Eliminar separadores tipo '---' o '***' o '___'
    t = re.sub(r'(?m)^[\s\-_*]{3,}\s*$', '', t)
    # Eliminar encabezados tipo '# ', '## ', '### '
    t = re.sub(r'(?m)^#{1,6}\s*', '', t)
    # Eliminar negritas y cursivas markdown: **texto** o *texto* o __texto__
    t = re.sub(r'\*\*([^*]+)\*\*', r'\1', t)
    t = re.sub(r'__([^_]+)__', r'\1', t)
    # Eliminar viñetas de listas al inicio de línea: '- ', '* ', '• '
    t = re.sub(r'(?m)^[\s]*[-*•]\s+', '', t)
    # Reemplazar comillas tipográficas raras por estándar
    t = t.replace('“', '"').replace('”', '"').replace('‘', "'").replace('’', "'")
    # Limpiar espacios múltiples y saltos excesivos
    t = re.sub(r"[ \t]{2,}", " ", t)
    t = re.sub(r"\n{3,}", "\n\n", t).strip()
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

        entrada = linea.strip()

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
                    max_tokens=100,
                    temperature=0.2
                )
                tit = res.choices[0].message.content.strip().replace("\n", " ").replace('"', '').replace('.', '').strip()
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
            texto = preguntar(entrada)
            texto_sin_formulas, formulas = extraer_formulas(texto)

            texto_escapado = texto_sin_formulas.replace("\n", "\\n")
            print(f"RESPUESTA:{texto_escapado}")

            for formula in formulas:
                ruta_imagen = renderizar_formula(formula)
                ruta_imagen = ruta_imagen.replace("\\", "/")
                print(f"PIZARRA:{ruta_imagen}")
        except Exception as e:
            registrar_error_log("loop principal", e)
            mensaje = str(e).replace("\n", " ")
            print(f"ERROR:{mensaje}")

        sys.stdout.flush()


if __name__ == "__main__":
    main()