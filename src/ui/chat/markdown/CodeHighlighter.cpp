#include "CodeHighlighter.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace CodeHighlighter {

namespace {

    /** @brief How one language is read. */
    struct Language {
        QString lineComment;           ///< "//", "#" or "--"; empty for none.
        QString altLineComment;        ///< A second line comment, such as PHP's "#".
        QString blockOpen, blockClose; ///< "/*" and "*/"; empty for none.
        QString quotes;                ///< Characters that open a string.
        bool tripleQuotes   = false;   ///< Python's """ and '''.
        bool preprocessor   = false;   ///< A '#' at the start of a line opens a directive.
        bool caseless       = false;   ///< Keywords match regardless of case, as in SQL.
        bool dollarVars     = false;   ///< $name and ${...}, as in shells and PHP.
        bool decorators     = false;   ///< @name, as in Python and Java.
        QSet<QString> keywords, types, literals;
    };

    QSet<QString> words(const char* list) {
        QSet<QString> out;
        for (const QString& w : QString::fromLatin1(list).split(QLatin1Char(' '), Qt::SkipEmptyParts)) out.insert(w);
        return out;
    }

    Language cFamily(const char* keywords, const char* types, const char* literals, const char* quotes, bool pp) {
        Language l;
        l.lineComment = QStringLiteral("//");
        l.blockOpen = QStringLiteral("/*");
        l.blockClose = QStringLiteral("*/");
        l.quotes = QString::fromLatin1(quotes);
        l.preprocessor = pp;
        l.keywords = words(keywords);
        l.types = words(types);
        l.literals = words(literals);
        return l;
    }

    const QHash<QString, Language>& languages() {
        static const QHash<QString, Language> table = [] {
            QHash<QString, Language> t;
            auto alias = [&t](const Language& l, std::initializer_list<const char*> names) {
                for (const char* n : names) t.insert(QString::fromLatin1(n), l);
            };

            const char* cKeywords = "if else for while do switch case default break continue return goto sizeof typedef struct union enum static extern const volatile inline register restrict";
            const char* cTypes = "void char short int long float double signed unsigned bool size_t ssize_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t FILE";
            alias(cFamily(cKeywords, cTypes, "NULL true false", "\"'", true), { "c", "h" });

            alias(cFamily("if else for while do switch case default break continue return goto sizeof typedef struct union enum static extern const volatile inline class public private protected virtual override final template typename namespace using new delete this throw try catch operator friend explicit constexpr consteval noexcept static_cast dynamic_cast reinterpret_cast const_cast mutable co_await co_return co_yield concept requires decltype",
                          "void char short int long float double signed unsigned bool auto size_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t std string vector map unique_ptr shared_ptr QString QByteArray",
                          "nullptr NULL true false", "\"'", true), { "cpp", "c++", "cc", "cxx", "hpp", "hh", "hxx" });

            alias(cFamily("if else for foreach while do switch case default break continue return goto class struct interface enum namespace using public private protected internal static readonly const virtual override abstract sealed new this base throw try catch finally async await var get set in out ref is as lock yield",
                          "void bool byte sbyte char short ushort int uint long ulong float double decimal string object dynamic Task List Dictionary",
                          "null true false", "\"'", true), { "cs", "csharp", "c#" });

            Language java = cFamily("if else for while do switch case default break continue return class interface enum extends implements package import public private protected static final abstract synchronized volatile transient native new this super throw throws try catch finally instanceof assert var record sealed permits yield",
                                    "void boolean byte char short int long float double String Object List Map Integer Long", "null true false", "\"'", false);
            java.decorators = true;
            alias(java, { "java" });

            Language kotlin = cFamily("if else for while do when break continue return class interface object enum package import public private protected internal open override abstract final val var fun this super throw try catch finally is as in companion data sealed suspend init constructor",
                                      "Unit Boolean Byte Char Short Int Long Float Double String Any List Map", "null true false", "\"'", false);
            kotlin.decorators = true;
            alias(kotlin, { "kotlin", "kt", "kts" });

            alias(cFamily("if else for range switch case default break continue return goto func package import type struct interface map chan go defer select var const fallthrough",
                          "bool byte rune int int8 int16 int32 int64 uint uint8 uint16 uint32 uint64 float32 float64 string error any", "nil true false iota", "\"'`", false), { "go", "golang" });

            alias(cFamily("if else for while loop match break continue return fn let mut const static struct enum trait impl pub use mod crate self super where as in move ref type unsafe async await dyn",
                          "i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Result Box Self", "None Some Ok Err true false", "\"", false), { "rust", "rs" });

            alias(cFamily("if else for while repeat switch case default break continue return func let var class struct enum protocol extension import public private internal fileprivate open static final override init deinit self super throw throws try catch guard defer in is as where",
                          "Int Double Float Bool String Character Array Dictionary Any Void", "nil true false", "\"", false), { "swift" });

            Language js = cFamily("if else for while do switch case default break continue return function class extends new this super throw try catch finally typeof instanceof in of var let const async await yield import export from as delete void static get set",
                                  "Array Object String Number Boolean Promise Map Set Date Error", "null undefined true false NaN Infinity", "\"'`", false);
            alias(js, { "js", "javascript", "jsx", "mjs", "cjs" });

            Language ts = js;
            ts.keywords += words("interface type enum implements declare namespace abstract public private protected readonly keyof infer is satisfies");
            ts.types += words("string number boolean any unknown never void object bigint symbol");
            alias(ts, { "ts", "typescript", "tsx" });

            Language php = cFamily("if else elseif for foreach while do switch case default break continue return function class interface trait extends implements new public private protected static abstract final const use namespace throw try catch finally echo print require include require_once include_once as match fn yield",
                                   "int float string bool array object mixed void self", "null true false", "\"'", false);
            php.altLineComment = QStringLiteral("#");
            php.dollarVars = true;
            alias(php, { "php" });

            alias(cFamily("if else for while do switch case default break continue return class extends implements new this super throw try catch finally import library part as is async await var final const late required static get set enum mixin",
                          "void int double num bool String List Map Set dynamic Future Stream", "null true false", "\"'", false), { "dart" });

            Language py;
            py.lineComment = QStringLiteral("#");
            py.quotes = QStringLiteral("\"'");
            py.tripleQuotes = true;
            py.decorators = true;
            py.keywords = words("if elif else for while break continue return def class import from as try except finally raise with lambda yield pass global nonlocal assert del in is not and or async await match case");
            py.types = words("int float str bool list dict set tuple bytes object type self cls");
            py.literals = words("None True False");
            alias(py, { "python", "py", "py3" });

            Language rb;
            rb.lineComment = QStringLiteral("#");
            rb.quotes = QStringLiteral("\"'");
            rb.keywords = words("if elsif else unless case when while until for in do end def class module return break next redo retry yield begin rescue ensure raise then self super require require_relative attr_accessor attr_reader lambda proc");
            rb.literals = words("nil true false");
            alias(rb, { "ruby", "rb" });

            Language sh;
            sh.lineComment = QStringLiteral("#");
            sh.quotes = QStringLiteral("\"'`");
            sh.dollarVars = true;
            sh.keywords = words("if then else elif fi for while until do done case esac in function return break continue local export readonly declare set unset shift exit source alias echo cd sudo");
            sh.literals = words("true false");
            alias(sh, { "bash", "sh", "shell", "zsh", "console", "shellscript" });

            Language sql;
            sql.lineComment = QStringLiteral("--");
            sql.blockOpen = QStringLiteral("/*");
            sql.blockClose = QStringLiteral("*/");
            sql.quotes = QStringLiteral("'\"`");
            sql.caseless = true;
            sql.keywords = words("select from where and or not insert into values update set delete create table alter add drop column index primary key foreign references join left right inner outer full on as group by order having limit offset distinct union all exists in is like between case when then else end if default unique constraint view database begin commit rollback transaction returning with");
            sql.types = words("int integer bigint smallint tinyint varchar char text boolean bool date datetime timestamp decimal numeric float double real blob json uuid serial");
            sql.literals = words("null true false");
            alias(sql, { "sql", "mysql", "postgres", "postgresql", "sqlite", "mariadb" });

            Language lua;
            lua.lineComment = QStringLiteral("--");
            lua.quotes = QStringLiteral("\"'");
            lua.keywords = words("if then else elseif end for while do repeat until function local return break in and or not goto");
            lua.literals = words("nil true false");
            alias(lua, { "lua" });

            Language json;
            json.quotes = QStringLiteral("\"");
            json.literals = words("null true false");
            alias(json, { "json", "jsonc", "json5" });

            Language yaml;
            yaml.lineComment = QStringLiteral("#");
            yaml.quotes = QStringLiteral("\"'");
            yaml.literals = words("null true false yes no on off ~");
            alias(yaml, { "yaml", "yml" });

            Language css;
            css.blockOpen = QStringLiteral("/*");
            css.blockClose = QStringLiteral("*/");
            css.quotes = QStringLiteral("\"'");
            css.keywords = words("important inherit initial unset auto none");
            alias(css, { "css", "scss", "less" });
            return t;
        }();
        return table;
    }

    QString normalised(const QString& language) {
        // The info string may carry more after the name ("cpp title=x").
        return language.trimmed().section(QLatin1Char(' '), 0, 0).toLower();
    }

    bool isMarkup(const QString& lang) {
        static const QSet<QString> names = words("html htm xml svg xhtml vue");
        return names.contains(lang);
    }

    bool isDiff(const QString& lang) { return lang == QLatin1String("diff") || lang == QLatin1String("patch"); }

    QVector<Token> tokenizeDiff(const QString& code) {
        QVector<Token> out;
        int pos = 0;
        for (const QString& line : code.split(QLatin1Char('\n'))) {
            if (line.startsWith(QLatin1String("+++")) || line.startsWith(QLatin1String("---")) || line.startsWith(QLatin1String("@@")))
                out.append({ pos, static_cast<int>(line.size()), Kind::Comment });
            else if (line.startsWith(QLatin1Char('+')))
                out.append({ pos, static_cast<int>(line.size()), Kind::Inserted });
            else if (line.startsWith(QLatin1Char('-')))
                out.append({ pos, static_cast<int>(line.size()), Kind::Deleted });
            pos += line.size() + 1;
        }
        return out;
    }

    QVector<Token> tokenizeMarkup(const QString& code) {
        static const QRegularExpression pieces(QStringLiteral(
            "(<!--[\\s\\S]*?-->)|(</?)([A-Za-z][\\w:.-]*)|\\s([A-Za-z_:][\\w:.-]*)(?==)|(\"[^\"]*\"|'[^']*')"));

        QVector<Token> out;
        for (auto it = pieces.globalMatch(code); it.hasNext();) {
            const auto m = it.next();
            if (m.capturedLength(1) > 0)      out.append({ static_cast<int>(m.capturedStart(1)), static_cast<int>(m.capturedLength(1)), Kind::Comment });
            else if (m.capturedLength(3) > 0) out.append({ static_cast<int>(m.capturedStart(3)), static_cast<int>(m.capturedLength(3)), Kind::Keyword });
            else if (m.capturedLength(4) > 0) out.append({ static_cast<int>(m.capturedStart(4)), static_cast<int>(m.capturedLength(4)), Kind::Type });
            else if (m.capturedLength(5) > 0) out.append({ static_cast<int>(m.capturedStart(5)), static_cast<int>(m.capturedLength(5)), Kind::String });
        }
        return out;
    }

    bool isIdentStart(QChar c) { return c.isLetter() || c == QLatin1Char('_'); }
    bool isIdentPart(QChar c)  { return c.isLetterOrNumber() || c == QLatin1Char('_'); }
}

bool supports(const QString& language) {
    const QString lang = normalised(language);
    return languages().contains(lang) || isMarkup(lang) || isDiff(lang);
}

QVector<Token> tokenize(const QString& code, const QString& language) {
    const QString lang = normalised(language);
    if (isDiff(lang))   return tokenizeDiff(code);
    if (isMarkup(lang)) return tokenizeMarkup(code);

    const auto found = languages().constFind(lang);
    if (found == languages().constEnd()) return {};
    const Language& l = *found;

    QVector<Token> out;
    const int n = static_cast<int>(code.size());
    bool lineStart = true;
    int i = 0;

    auto startsWith = [&code, n](int at, const QString& s) {
        return !s.isEmpty() && at + s.size() <= n && QStringView(code).mid(at, s.size()) == s;
    };
    auto push = [&out](int start, int end, Kind kind) {
        if (end > start) out.append({ start, end - start, kind });
    };

    while (i < n) {
        const QChar c = code[i];

        if (c == QLatin1Char('\n')) { lineStart = true; ++i; continue; }
        if (c.isSpace()) { ++i; continue; }

        // Preprocessor directive: the word, then an include path if there is one.
        if (l.preprocessor && lineStart && c == QLatin1Char('#')) {
            int j = i + 1;
            while (j < n && code[j].isSpace() && code[j] != QLatin1Char('\n')) ++j;
            while (j < n && isIdentPart(code[j])) ++j;
            push(i, j, Kind::Preprocessor);

            int k = j;
            while (k < n && (code[k] == QLatin1Char(' ') || code[k] == QLatin1Char('\t'))) ++k;
            if (k < n && (code[k] == QLatin1Char('<') || code[k] == QLatin1Char('"'))) {
                const QChar close = code[k] == QLatin1Char('<') ? QLatin1Char('>') : QLatin1Char('"');
                int e = code.indexOf(close, k + 1);
                const int eol = code.indexOf(QLatin1Char('\n'), k);
                if (e < 0 || (eol >= 0 && e > eol)) e = (eol < 0 ? n : eol) - 1;
                push(k, e + 1, Kind::String);
                i = e + 1;
            } else {
                i = j;
            }
            lineStart = false;
            continue;
        }

        lineStart = false;

        if (startsWith(i, l.blockOpen)) {
            int e = code.indexOf(l.blockClose, i + l.blockOpen.size());
            e = e < 0 ? n : e + static_cast<int>(l.blockClose.size());
            push(i, e, Kind::Comment);
            i = e;
            continue;
        }

        if (startsWith(i, l.lineComment) || startsWith(i, l.altLineComment)) {
            int e = code.indexOf(QLatin1Char('\n'), i);
            if (e < 0) e = n;
            push(i, e, Kind::Comment);
            i = e;
            continue;
        }

        if (l.quotes.contains(c)) {
            if (l.tripleQuotes && startsWith(i, QString(3, c))) {
                int e = code.indexOf(QString(3, c), i + 3);
                e = e < 0 ? n : e + 3;
                push(i, e, Kind::String);
                i = e;
                continue;
            }

            // A backtick string may span lines; the others end at the line.
            const bool multiline = c == QLatin1Char('`');
            int j = i + 1;
            while (j < n && code[j] != c && (multiline || code[j] != QLatin1Char('\n'))) {
                if (code[j] == QLatin1Char('\\') && j + 1 < n) ++j;
                ++j;
            }

            const int e = (j < n && code[j] == c) ? j + 1 : j;
            push(i, e, Kind::String);
            i = e;
            continue;
        }

        if (c.isDigit() || (c == QLatin1Char('.') && i + 1 < n && code[i + 1].isDigit())) {
            if (i > 0 && isIdentPart(code[i - 1])) { ++i; continue; }

            int j = i + 1;
            while (j < n && (code[j].isLetterOrNumber() || code[j] == QLatin1Char('.') || code[j] == QLatin1Char('_')
                             || ((code[j] == QLatin1Char('+') || code[j] == QLatin1Char('-'))
                                 && (code[j - 1] == QLatin1Char('e') || code[j - 1] == QLatin1Char('E'))))) ++j;
            push(i, j, Kind::Number);
            i = j;
            continue;
        }

        if (l.dollarVars && c == QLatin1Char('$') && i + 1 < n) {
            int j = i + 1;
            if (code[j] == QLatin1Char('{')) {
                const int e = code.indexOf(QLatin1Char('}'), j);
                j = e < 0 ? n : e + 1;
            } else {
                while (j < n && isIdentPart(code[j])) ++j;
            }

            if (j > i + 1) { push(i, j, Kind::Type); i = j; continue; }
        }

        if (l.decorators && c == QLatin1Char('@') && i + 1 < n && isIdentStart(code[i + 1])) {
            int j = i + 1;
            while (j < n && (isIdentPart(code[j]) || code[j] == QLatin1Char('.'))) ++j;
            push(i, j, Kind::Function);
            i = j;
            continue;
        }

        if (isIdentStart(c)) {
            int j = i + 1;
            while (j < n && isIdentPart(code[j])) ++j;
            const QString word = code.mid(i, j - i);
            const QString key = l.caseless ? word.toLower() : word;

            if (l.keywords.contains(key))      push(i, j, Kind::Keyword);
            else if (l.types.contains(key))    push(i, j, Kind::Type);
            else if (l.literals.contains(key)) push(i, j, Kind::Literal);
            else {
                int k = j;
                while (k < n && (code[k] == QLatin1Char(' ') || code[k] == QLatin1Char('\t'))) ++k;
                if (k < n && code[k] == QLatin1Char('(')) push(i, j, Kind::Function);
            }

            i = j;
            continue;
        }

        ++i;
    }

    return out;
}

}
