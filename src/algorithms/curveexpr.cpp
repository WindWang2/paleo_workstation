// 层：数据
#include "algorithms/curveexpr.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace paleo::curveexpr
{
namespace
{
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

bool validateUtf8AndControl(const std::string &text, CompileDiagnostic *diag)
{
  const std::size_t len = text.size();
  std::size_t i = 0;
  while (i < len)
  {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == 0)
    {
      if (diag)
      {
        diag->code = CompileErrorCode::EmbeddedNul;
        diag->offset = i;
        diag->message = "embedded NUL byte in expression";
      }
      return false;
    }
    if (c < 0x20)
    {
      if (c != '\t' && c != '\r' && c != '\n')
      {
        if (diag)
        {
          diag->code = CompileErrorCode::InvalidUtf8OrControl;
          diag->offset = i;
          diag->message = "control character in expression";
        }
        return false;
      }
      ++i;
      continue;
    }
    if (c == 0x7f)
    {
      if (diag)
      {
        diag->code = CompileErrorCode::InvalidUtf8OrControl;
        diag->offset = i;
        diag->message = "control character in expression";
      }
      return false;
    }
    if (c < 0x80)
    {
      ++i;
      continue;
    }
    std::size_t seqLen = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0)
    {
      seqLen = 2;
      cp = c & 0x1F;
    }
    else if ((c & 0xF0) == 0xE0)
    {
      seqLen = 3;
      cp = c & 0x0F;
    }
    else if ((c & 0xF8) == 0xF0)
    {
      seqLen = 4;
      cp = c & 0x07;
    }
    else
    {
      if (diag)
      {
        diag->code = CompileErrorCode::InvalidUtf8OrControl;
        diag->offset = i;
        diag->message = "invalid UTF-8 byte sequence in expression";
      }
      return false;
    }
    if (i + seqLen > len)
    {
      if (diag)
      {
        diag->code = CompileErrorCode::InvalidUtf8OrControl;
        diag->offset = i;
        diag->message = "truncated UTF-8 byte sequence in expression";
      }
      return false;
    }
    for (std::size_t k = 1; k < seqLen; ++k)
    {
      const unsigned char cont = static_cast<unsigned char>(text[i + k]);
      if ((cont & 0xC0) != 0x80)
      {
        if (diag)
        {
          diag->code = CompileErrorCode::InvalidUtf8OrControl;
          diag->offset = i;
          diag->message = "invalid UTF-8 continuation byte in expression";
        }
        return false;
      }
      cp = (cp << 6) | (cont & 0x3F);
    }
    const bool overlong = (seqLen == 2 && cp < 0x80) || (seqLen == 3 && cp < 0x800)
                          || (seqLen == 4 && cp < 0x10000);
    const bool surrogateOrHigh = (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF;
    if (overlong || surrogateOrHigh)
    {
      if (diag)
      {
        diag->code = CompileErrorCode::InvalidUtf8OrControl;
        diag->offset = i;
        diag->message = "invalid Unicode scalar value in expression";
      }
      return false;
    }
    i += seqLen;
  }
  return true;
}

bool isAsciiDigit(char c)
{
  return c >= '0' && c <= '9';
}

bool isAsciiAlpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAsciiAlnum(char c)
{
  return isAsciiDigit(c) || isAsciiAlpha(c);
}

std::string formatCanonicalProgram(const std::vector<detail::ExprNode> &nodes,
                                   const std::vector<std::string> &used,
                                   int root)
{
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "v1|root=" + std::to_string(root) + "|vars=";
  for (std::size_t i = 0; i < used.size(); ++i)
  {
    if (i > 0)
      out += ',';
    out += used[i];
  }
  out += "|nodes=";
  for (std::size_t i = 0; i < nodes.size(); ++i)
  {
    if (i > 0)
      out += ';';
    const detail::ExprNode &nd = nodes[i];
    out += std::to_string(static_cast<int>(nd.op));
    out += ':';
    out += std::to_string(nd.varSlot);
    out += ':';
    out += std::to_string(nd.a);
    out += ':';
    out += std::to_string(nd.b);
    out += ':';
    out += std::to_string(nd.c);
    out += ':';
    std::uint64_t bits = 0;
    std::memcpy(&bits, &nd.num, sizeof(bits));
    for (int shift = 60; shift >= 0; shift -= 4)
      out += kHex[(bits >> shift) & 0xF];
  }
  return out;
}

struct Token
{
  enum class Kind { Number, Ident, Op, End } kind = Kind::End;
  std::string text;
  double num = 0.0;
  size_t offset = 0;
};

class Lexer
{
public:
  explicit Lexer(const std::string &text, bool strictDecimalNumbers = false)
      : m_text(text), m_strictDecimalNumbers(strictDecimalNumbers)
  {
  }

  // 取下一 token；词法错误（非法字符/坏数字）置 error 并返回 End。
  Token next()
  {
    while (m_pos < m_text.size()
           && (m_text[m_pos] == ' ' || m_text[m_pos] == '\t'
               || m_text[m_pos] == '\r' || m_text[m_pos] == '\n'))
      ++m_pos;
    Token t;
    t.offset = m_pos;
    if (m_pos >= m_text.size())
      return t; // End
    const char c = m_text[m_pos];
    if (m_strictDecimalNumbers)
    {
      if (isAsciiDigit(c))
      {
        const size_t start = m_pos;
        size_t p = m_pos;
        while (p < m_text.size() && isAsciiDigit(m_text[p]))
          ++p;
        if (p < m_text.size() && m_text[p] == '.')
        {
          ++p;
          if (p >= m_text.size() || !isAsciiDigit(m_text[p]))
          {
            fail("malformed decimal fraction", start, CompileErrorCode::MalformedNumber);
            return t;
          }
          while (p < m_text.size() && isAsciiDigit(m_text[p]))
            ++p;
        }
        if (p < m_text.size() && (m_text[p] == 'e' || m_text[p] == 'E'))
        {
          ++p;
          if (p < m_text.size() && (m_text[p] == '+' || m_text[p] == '-'))
            ++p;
          if (p >= m_text.size() || !isAsciiDigit(m_text[p]))
          {
            fail("malformed numeric exponent", start, CompileErrorCode::MalformedNumber);
            return t;
          }
          while (p < m_text.size() && isAsciiDigit(m_text[p]))
            ++p;
        }
        if (p < m_text.size()
            && (isAsciiAlnum(m_text[p]) || m_text[p] == '_' || m_text[p] == '.'))
        {
          fail("malformed number literal", start, CompileErrorCode::MalformedNumber);
          return t;
        }
        double value = 0.0;
        const char *begin = m_text.data() + start;
        const char *end = m_text.data() + p;
        const std::from_chars_result parsed =
            std::from_chars(begin, end, value, std::chars_format::general);
        if (parsed.ec == std::errc::result_out_of_range || !std::isfinite(value))
        {
          fail("numeric literal out of finite double range", start,
               CompileErrorCode::NonFiniteNumberLiteral);
          return t;
        }
        if (parsed.ec != std::errc{} || parsed.ptr != end)
        {
          fail("malformed number literal", start, CompileErrorCode::MalformedNumber);
          return t;
        }
        t.kind = Token::Kind::Number;
        t.num = value;
        t.text = m_text.substr(start, p - start);
        m_pos = p;
        return t;
      }
      if (isAsciiAlpha(c) || c == '_')
      {
        const size_t start = m_pos;
        while (m_pos < m_text.size()
               && (isAsciiAlnum(m_text[m_pos]) || m_text[m_pos] == '_'))
          ++m_pos;
        t.kind = Token::Kind::Ident;
        t.text = m_text.substr(start, m_pos - start);
        return t;
      }
    }
    else
    {
      if (std::isdigit(static_cast<unsigned char>(c))
          || (c == '.' && m_pos + 1 < m_text.size()
              && std::isdigit(static_cast<unsigned char>(m_text[m_pos + 1]))))
      {
        const char *begin = m_text.c_str() + m_pos;
        char *end = nullptr;
        t.num = std::strtod(begin, &end);
        const size_t len = static_cast<size_t>(end - begin);
        if (len == 0)
        {
          fail("malformed number", m_pos, CompileErrorCode::MalformedNumber);
          return t;
        }
        t.kind = Token::Kind::Number;
        t.text = m_text.substr(m_pos, len);
        m_pos += len;
        return t;
      }
      if (std::isalpha(static_cast<unsigned char>(c)) || c == '_')
      {
        const size_t start = m_pos;
        while (m_pos < m_text.size()
               && (std::isalnum(static_cast<unsigned char>(m_text[m_pos]))
                   || m_text[m_pos] == '_'))
          ++m_pos;
        t.kind = Token::Kind::Ident;
        t.text = m_text.substr(start, m_pos - start);
        return t;
      }
    }
    const auto twoChar = [&](char a, char b) {
      return c == a && m_pos + 1 < m_text.size() && m_text[m_pos + 1] == b;
    };
    if (twoChar('<', '=') || twoChar('>', '=') || twoChar('=', '=')
        || twoChar('!', '=') || twoChar('&', '&') || twoChar('|', '|'))
    {
      t.kind = Token::Kind::Op;
      t.text = m_text.substr(m_pos, 2);
      m_pos += 2;
      return t;
    }
    if (c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == '('
        || c == ')' || c == ',' || c == '<' || c == '>' || c == '!')
    {
      t.kind = Token::Kind::Op;
      t.text = std::string(1, c);
      ++m_pos;
      return t;
    }
    const unsigned char uc = static_cast<unsigned char>(c);
    if (uc >= 0x20 && uc <= 0x7e)
      fail(std::string("unexpected character '") + c + "'", m_pos,
           CompileErrorCode::UnexpectedCharacter);
    else
      fail("unexpected non-ASCII or control character", m_pos,
           CompileErrorCode::UnexpectedCharacter);
    return t; // End
  }

  bool hasError() const { return !m_error.empty(); }
  const std::string &error() const { return m_error; }
  size_t errorOffset() const { return m_errorOffset; }
  CompileErrorCode errorCode() const { return m_errorCode; }

private:
  void fail(const std::string &msg, size_t off, CompileErrorCode code)
  {
    if (m_error.empty())
    {
      m_error = msg;
      m_errorOffset = off;
      m_errorCode = code;
    }
  }
  const std::string &m_text;
  bool m_strictDecimalNumbers = false;
  size_t m_pos = 0;
  std::string m_error;
  size_t m_errorOffset = 0;
  CompileErrorCode m_errorCode = CompileErrorCode::None;
};

struct ParserLimits
{
  int maxNestingDepth = 256;
  int maxNodes = 0;         // 0 = unlimited at parse time (legacy)
  int maxTreeDepth = 4096;
  size_t maxVariables = 0;  // 0 = unlimited (legacy)
  int maxFunctionArgs = 0;  // 0 = unlimited (legacy)
};

class Parser
{
public:
  Parser(const std::string &text, const std::vector<std::string> &variables,
         const ParserLimits &limits = {}, bool strictDecimalNumbers = false)
      : m_lexer(text, strictDecimalNumbers), m_variables(variables), m_limits(limits)
  {
    m_tok = m_lexer.next();
    m_initialEmpty = (m_tok.kind == Token::Kind::End && !m_lexer.hasError());
  }

  // 成功：返回根节点下标；失败：-1 且 error() 带位置。
  int parseExpr()
  {
    if (failed())
      return -1;
    if (m_initialEmpty)
      return err("empty expression", 0, CompileErrorCode::EmptyExpression);
    int node = parseOr();
    if (failed())
      return -1;
    if (m_tok.kind != Token::Kind::End)
      return err("trailing characters after expression", m_tok.offset,
                 CompileErrorCode::TrailingCharacters, m_tok.text);
    return node;
  }

  bool failed() const { return m_failed || m_lexer.hasError(); }
  std::string error() const
  {
    if (m_lexer.hasError())
      return atOffset(m_lexer.error(), m_lexer.errorOffset());
    return atOffset(m_error, m_errorOffset);
  }
  CompileErrorCode errorCode() const
  {
    return m_lexer.hasError() ? m_lexer.errorCode() : m_errorCode;
  }
  size_t errorOffset() const
  {
    return m_lexer.hasError() ? m_lexer.errorOffset() : m_errorOffset;
  }
  std::string rawErrorMessage() const
  {
    return m_lexer.hasError() ? m_lexer.error() : m_error;
  }
  const std::string &errorSymbol() const { return m_errorSymbol; }
  int maxDepthSeen() const { return m_maxDepthSeen; }

  std::vector<detail::ExprNode> takeNodes() { return std::move(m_nodes); }
  std::vector<std::string> takeUsed() { return std::move(m_used); }

private:
  static std::string atOffset(const std::string &msg, size_t off)
  {
    return "offset " + std::to_string(off) + ": " + msg;
  }
  int err(const std::string &msg, size_t off,
          CompileErrorCode code = CompileErrorCode::UnexpectedToken,
          const std::string &symbol = {})
  {
    if (!m_failed)
    {
      m_error = msg;
      m_errorOffset = off;
      m_errorCode = code;
      m_errorSymbol = symbol;
      m_failed = true;
    }
    return -1;
  }
  int m_depth = 0;
  void advance() { m_tok = m_lexer.next(); }
  bool eat(const char *op)
  {
    if (m_tok.kind == Token::Kind::Op && m_tok.text == op)
    {
      advance();
      return true;
    }
    return false;
  }
  bool expect(const char *op, const std::string &what,
              CompileErrorCode code = CompileErrorCode::MissingClosingParen)
  {
    if (eat(op))
      return true;
    err(what + " (expected '" + op + "')", m_tok.offset, code);
    return false;
  }
  int addNode(detail::Op op, int a = -1, int b = -1, int c = -1, double num = 0.0,
              int varSlot = -1, size_t off = 0)
  {
    if (m_limits.maxNodes > 0 && static_cast<int>(m_nodes.size()) >= m_limits.maxNodes)
      return err("expression node limit exceeded (limit " + std::to_string(m_limits.maxNodes) + ")",
                 off, CompileErrorCode::NodeLimitExceeded);
    int depth = 1;
    for (const int child : {a, b, c})
    {
      if (child >= 0 && static_cast<size_t>(child) < m_nodeDepths.size())
        depth = std::max(depth, m_nodeDepths[static_cast<size_t>(child)] + 1);
    }
    if (m_limits.maxTreeDepth > 0 && depth > m_limits.maxTreeDepth)
      return err("expression too long/deep to evaluate (tree depth limit "
                     + std::to_string(m_limits.maxTreeDepth) + ")",
                 off, CompileErrorCode::DepthLimitExceeded);
    detail::ExprNode n;
    n.op = op;
    n.a = a;
    n.b = b;
    n.c = c;
    n.num = num;
    n.varSlot = varSlot;
    m_nodes.push_back(n);
    m_nodeDepths.push_back(depth);
    m_maxDepthSeen = std::max(m_maxDepthSeen, depth);
    return static_cast<int>(m_nodes.size()) - 1;
  }

  // or := and ( '||' and )*
  int parseOr()
  {
    int lhs = parseAnd();
    if (failed())
      return -1;
    while (m_tok.kind == Token::Kind::Op && m_tok.text == "||")
    {
      const size_t off = m_tok.offset;
      advance();
      int rhs = parseAnd();
      if (failed())
        return -1;
      lhs = addNode(detail::Op::Or, lhs, rhs, -1, 0.0, -1, off);
      if (failed())
        return -1;
    }
    return lhs;
  }

  // and := cmp ( '&&' cmp )*
  int parseAnd()
  {
    int lhs = parseCmp();
    if (failed())
      return -1;
    while (m_tok.kind == Token::Kind::Op && m_tok.text == "&&")
    {
      const size_t off = m_tok.offset;
      advance();
      int rhs = parseCmp();
      if (failed())
        return -1;
      lhs = addNode(detail::Op::And, lhs, rhs, -1, 0.0, -1, off);
      if (failed())
        return -1;
    }
    return lhs;
  }

  static bool isCmpOp(const std::string &t)
  {
    return t == "<" || t == "<=" || t == ">" || t == ">=" || t == "==" || t == "!=";
  }

  // cmp := add ( cmpop add )*   左结合链
  int parseCmp()
  {
    int lhs = parseAdd();
    if (failed())
      return -1;
    while (m_tok.kind == Token::Kind::Op && isCmpOp(m_tok.text))
    {
      const std::string op = m_tok.text;
      const size_t off = m_tok.offset;
      advance();
      int rhs = parseAdd();
      if (failed())
        return -1;
      detail::Op o = op == "<" ? detail::Op::Lt
                    : op == "<=" ? detail::Op::Le
                    : op == ">" ? detail::Op::Gt
                    : op == ">=" ? detail::Op::Ge
                    : op == "==" ? detail::Op::Eq
                                 : detail::Op::Ne;
      lhs = addNode(o, lhs, rhs, -1, 0.0, -1, off);
      if (failed())
        return -1;
    }
    return lhs;
  }

  // add := mul ( ('+'|'-') mul )*
  int parseAdd()
  {
    int lhs = parseMul();
    if (failed())
      return -1;
    while (m_tok.kind == Token::Kind::Op && (m_tok.text == "+" || m_tok.text == "-"))
    {
      const bool plus = m_tok.text == "+";
      const size_t off = m_tok.offset;
      advance();
      int rhs = parseMul();
      if (failed())
        return -1;
      lhs = addNode(plus ? detail::Op::Add : detail::Op::Sub, lhs, rhs, -1, 0.0, -1, off);
      if (failed())
        return -1;
    }
    return lhs;
  }

  // mul := unary ( ('*'|'/') unary )*
  int parseMul()
  {
    int lhs = parseUnary();
    if (failed())
      return -1;
    while (m_tok.kind == Token::Kind::Op && (m_tok.text == "*" || m_tok.text == "/"))
    {
      const bool mul = m_tok.text == "*";
      const size_t off = m_tok.offset;
      advance();
      int rhs = parseUnary();
      if (failed())
        return -1;
      lhs = addNode(mul ? detail::Op::Mul : detail::Op::Div, lhs, rhs, -1, 0.0, -1, off);
      if (failed())
        return -1;
    }
    return lhs;
  }

  // PW-089：递归下降每层括号/一元/幂都回到 parseUnary——无界嵌套（20 万层
  // '('）直接栈溢出段错误。限深后报错；求值树深度另在 compile() 校验。
  struct DepthGuard
  {
    int &depth;
    explicit DepthGuard(int &d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
  };

  // unary := ('-'|'!') unary | pow
  int parseUnary()
  {
    DepthGuard guard(m_depth);
    if (m_depth > m_limits.maxNestingDepth)
      return err("expression nested too deeply (limit "
                     + std::to_string(m_limits.maxNestingDepth) + ")",
                 m_tok.offset, CompileErrorCode::DepthLimitExceeded);
    if (m_tok.kind == Token::Kind::Op && m_tok.text == "-")
    {
      const size_t off = m_tok.offset;
      advance();
      int inner = parseUnary();
      if (failed())
        return -1;
      return addNode(detail::Op::Neg, inner, -1, -1, 0.0, -1, off);
    }
    if (m_tok.kind == Token::Kind::Op && m_tok.text == "!")
    {
      const size_t off = m_tok.offset;
      advance();
      int inner = parseUnary();
      if (failed())
        return -1;
      return addNode(detail::Op::Not, inner, -1, -1, 0.0, -1, off);
    }
    return parsePow();
  }

  // pow := primary ( '^' unary )?   右结合且指数允许一元负号（2^-3）
  int parsePow()
  {
    const size_t off = m_tok.offset;
    int base = parsePrimary();
    if (failed())
      return -1;
    if (m_tok.kind == Token::Kind::Op && m_tok.text == "^")
    {
      const size_t opOff = m_tok.offset;
      advance();
      int exp = parseUnary(); // 右递归：a^b^c = a^(b^c)
      if (failed())
        return -1;
      return addNode(detail::Op::Pow, base, exp, -1, 0.0, -1, opOff);
    }
    (void)off;
    return base;
  }

  static bool isKnownFunction(const std::string &name)
  {
    return name == "where" || name == "min" || name == "max" || name == "abs"
           || name == "ln" || name == "log10" || name == "sqrt" || name == "exp"
           || name == "pow" || name == "clamp";
  }

  int varSlotFor(const std::string &name, size_t off)
  {
    for (size_t i = 0; i < m_used.size(); ++i)
      if (m_used[i] == name)
        return static_cast<int>(i);
    if (m_limits.maxVariables > 0 && m_used.size() >= m_limits.maxVariables)
    {
      err("too many variables in expression (limit "
              + std::to_string(m_limits.maxVariables) + ")",
          off, CompileErrorCode::TooManyVariables, name);
      return -1;
    }
    m_used.push_back(name);
    return static_cast<int>(m_used.size()) - 1;
  }

  // 实参表：已消费 '('，解析到 ')'（调用方先 eat("(") 成功后才进来）。
  bool parseArgList(const std::string &fnName, size_t fnOffset, std::vector<int> *args)
  {
    args->clear();
    if (eat(")"))
      return true;
    for (;;)
    {
      if (m_limits.maxFunctionArgs > 0 && static_cast<int>(args->size()) >= m_limits.maxFunctionArgs)
      {
        err("too many arguments for " + fnName + "()", fnOffset,
            CompileErrorCode::WrongArity, fnName);
        return false;
      }
      int a = parseOr();
      if (failed())
        return false;
      args->push_back(a);
      if (eat(","))
        continue;
      return expect(")", "missing ')' after " + fnName + "(...) arguments");
    }
  }

  int parsePrimary()
  {
    if (m_tok.kind == Token::Kind::Number)
    {
      const size_t off = m_tok.offset;
      const double num = m_tok.num;
      advance();
      return addNode(detail::Op::Num, -1, -1, -1, num, -1, off);
    }
    if (m_tok.kind == Token::Kind::Ident)
    {
      const std::string name = m_tok.text;
      const size_t off = m_tok.offset;
      advance();
      if (eat("("))
      {
        std::vector<int> args;
        if (!parseArgList(name, off, &args))
          return -1;
        auto arityOk = [&](int want) {
          if (static_cast<int>(args.size()) != want)
          {
            err(name + "() takes " + std::to_string(want) + " argument(s), got "
                    + std::to_string(args.size()),
                off, CompileErrorCode::WrongArity, name);
            return false;
          }
          return true;
        };
        if (name == "where" || name == "clamp")
        {
          if (!arityOk(3))
            return -1;
          return addNode(name == "where" ? detail::Op::Where : detail::Op::Clamp,
                         args[0], args[1], args[2], 0.0, -1, off);
        }
        if (name == "min" || name == "max" || name == "pow")
        {
          if (!arityOk(2))
            return -1;
          return addNode(name == "min" ? detail::Op::Min
                          : name == "max" ? detail::Op::Max
                                          : detail::Op::PowFn,
                         args[0], args[1], -1, 0.0, -1, off);
        }
        if (name == "abs" || name == "ln" || name == "log10" || name == "sqrt"
            || name == "exp")
        {
          if (!arityOk(1))
            return -1;
          const detail::Op o = name == "abs" ? detail::Op::Abs
                               : name == "ln" ? detail::Op::Ln
                               : name == "log10" ? detail::Op::Log10
                               : name == "sqrt" ? detail::Op::Sqrt
                                                : detail::Op::Exp;
          return addNode(o, args[0], -1, -1, 0.0, -1, off);
        }
        return err("unknown function '" + name + "'", off,
                   CompileErrorCode::UnknownFunction, name);
      }
      if (isKnownFunction(name))
        return err("function " + name + "() needs '(...)'", off,
                   CompileErrorCode::FunctionNeedsParens, name);
      bool known = false;
      for (const auto &v : m_variables)
      {
        if (v == name)
        {
          known = true;
          break;
        }
      }
      if (!known)
        return err("unknown curve '" + name + "'", off,
                   CompileErrorCode::UnknownVariable, name);
      const int slot = varSlotFor(name, off);
      if (slot < 0)
        return -1;
      return addNode(detail::Op::Var, -1, -1, -1, 0.0, slot, off);
    }
    if (eat("("))
    {
      int inner = parseOr();
      if (failed())
        return -1;
      if (!expect(")", "missing ')'"))
        return -1;
      return inner;
    }
    if (m_tok.kind == Token::Kind::End)
      return err("unexpected end of expression", m_tok.offset,
                 CompileErrorCode::UnexpectedEnd);
    return err("unexpected token '" + m_tok.text + "'", m_tok.offset,
               CompileErrorCode::UnexpectedToken, m_tok.text);
  }

  Lexer m_lexer;
  Token m_tok;
  const std::vector<std::string> &m_variables;
  ParserLimits m_limits;
  bool m_initialEmpty = false;
  std::vector<detail::ExprNode> m_nodes;
  std::vector<int> m_nodeDepths;
  int m_maxDepthSeen = 0;
  std::vector<std::string> m_used;
  bool m_failed = false;
  std::string m_error;
  size_t m_errorOffset = 0;
  CompileErrorCode m_errorCode = CompileErrorCode::None;
  std::string m_errorSymbol;
};

double evalNode(const std::vector<detail::ExprNode> &nodes, int idx,
                const double *const *valueSlots, int pointIdx)
{
  const detail::ExprNode &nd = nodes[idx];
  const double a = nd.a >= 0 ? evalNode(nodes, nd.a, valueSlots, pointIdx) : 0.0;
  const double b = nd.b >= 0 ? evalNode(nodes, nd.b, valueSlots, pointIdx) : 0.0;
  const double c = nd.c >= 0 ? evalNode(nodes, nd.c, valueSlots, pointIdx) : 0.0;
  using Op = detail::Op;
  switch (nd.op)
  {
    case Op::Num: return nd.num;
    case Op::Var: return valueSlots[nd.varSlot][pointIdx];
    case Op::Add: return a + b;
    case Op::Sub: return a - b;
    case Op::Mul: return a * b;
    case Op::Div: return a / b; // IEEE：x/0 → ±∞、0/0 → NaN（如实）
    case Op::Pow: return std::pow(a, b);
    case Op::Neg: return -a;
    case Op::Lt: return (std::isnan(a) || std::isnan(b)) ? kNan : (a < b ? 1.0 : 0.0);
    case Op::Le: return (std::isnan(a) || std::isnan(b)) ? kNan : (a <= b ? 1.0 : 0.0);
    case Op::Gt: return (std::isnan(a) || std::isnan(b)) ? kNan : (a > b ? 1.0 : 0.0);
    case Op::Ge: return (std::isnan(a) || std::isnan(b)) ? kNan : (a >= b ? 1.0 : 0.0);
    case Op::Eq: return (std::isnan(a) || std::isnan(b)) ? kNan : (a == b ? 1.0 : 0.0);
    case Op::Ne: return (std::isnan(a) || std::isnan(b)) ? kNan : (a != b ? 1.0 : 0.0);
    case Op::And:
      return (std::isnan(a) || std::isnan(b)) ? kNan
                                              : ((a != 0.0 && b != 0.0) ? 1.0 : 0.0);
    case Op::Or:
      return (std::isnan(a) || std::isnan(b)) ? kNan
                                              : ((a != 0.0 || b != 0.0) ? 1.0 : 0.0);
    case Op::Not: return std::isnan(a) ? kNan : (a != 0.0 ? 0.0 : 1.0);
    case Op::Where:
      // 选择语义：条件 NaN → NaN；否则取选中支（未选支即便含 ±∞/NaN
      // 也不污染——其值被丢弃）
      if (std::isnan(a))
        return kNan;
      return a != 0.0 ? b : c;
    case Op::Min: return (std::isnan(a) || std::isnan(b)) ? kNan : (a < b ? a : b);
    case Op::Max: return (std::isnan(a) || std::isnan(b)) ? kNan : (a > b ? a : b);
    case Op::Abs: return std::fabs(a);
    case Op::Ln: return std::log(a);
    case Op::Log10: return std::log10(a);
    case Op::Sqrt: return std::sqrt(a);
    case Op::Exp: return std::exp(a);
    case Op::PowFn: return std::pow(a, b);
    case Op::Clamp:
      if (std::isnan(a) || std::isnan(b) || std::isnan(c))
        return kNan;
      return a < b ? b : (a > c ? c : a);
  }
  return kNan;
}

} // namespace

CompiledExpr CompiledExpr::compile(const std::string &text,
                                   const std::vector<std::string> &variables,
                                   std::string *error)
{
  CompiledExpr out;
  Parser parser(text, variables);
  const int root = parser.parseExpr();
  if (parser.failed() || root < 0)
  {
    if (error)
      *error = parser.failed() ? parser.error() : "empty expression";
    return out;
  }
  std::vector<detail::ExprNode> nodes = parser.takeNodes();
  // PW-089：evalNode 按树深递归；左结合长链（1+1+…+1）解析是迭代的，但树深
  // 线性增长——同样会栈溢出。子节点总先于父节点入表，按下标一遍求深度。
  constexpr int kMaxTreeDepth = 4096;
  std::vector<int> depth(nodes.size(), 1);
  for (std::size_t i = 0; i < nodes.size(); ++i)
  {
    for (const int child : {nodes[i].a, nodes[i].b, nodes[i].c})
      if (child >= 0 && static_cast<std::size_t>(child) < i)
        depth[i] = std::max(depth[i], depth[static_cast<std::size_t>(child)] + 1);
    if (depth[i] > kMaxTreeDepth)
    {
      if (error)
        *error = "expression too long/deep to evaluate (tree depth limit " +
                 std::to_string(kMaxTreeDepth) + ")";
      return out;
    }
  }
  out.m_nodes = std::move(nodes);
  out.m_used = parser.takeUsed();
  out.m_root = root;
  return out;
}

CompiledExpr CompiledExpr::compileBounded(const std::string &text,
                                          const std::vector<std::string> &variables,
                                          const BoundedCompileOptions &options,
                                          CompileStats *stats,
                                          CompileDiagnostic *diagnostic)
{
  if (stats)
    *stats = CompileStats{};
  if (diagnostic)
    *diagnostic = CompileDiagnostic{};
  CompiledExpr out;

  const auto fail = [&](CompileErrorCode code, std::size_t offset,
                        const std::string &message, const std::string &symbol = {}) {
    if (diagnostic)
    {
      diagnostic->code = code;
      diagnostic->offset = offset;
      diagnostic->message = message;
      diagnostic->symbol = symbol;
    }
    return CompiledExpr{};
  };

  if (options.maxExpressionBytes > 0 && text.size() > options.maxExpressionBytes)
  {
    return fail(CompileErrorCode::ExpressionTooLong, options.maxExpressionBytes,
                "expression exceeds byte limit (" + std::to_string(options.maxExpressionBytes) + ")");
  }

  CompileDiagnostic utfDiag;
  if (!validateUtf8AndControl(text, &utfDiag))
    return fail(utfDiag.code, utfDiag.offset, utfDiag.message, utfDiag.symbol);

  ParserLimits limits;
  limits.maxNestingDepth = options.maxParserNesting > 0 ? options.maxParserNesting : 128;
  limits.maxNodes = options.maxNodes > 0 ? options.maxNodes : 1024;
  limits.maxTreeDepth = options.maxTreeDepth > 0 ? options.maxTreeDepth : 128;
  limits.maxVariables = options.maxVariables > 0 ? options.maxVariables : 8;
  limits.maxFunctionArgs = 8;

  Parser parser(text, variables, limits, options.strictDecimalNumbers);
  const int root = parser.parseExpr();
  if (parser.failed() || root < 0)
  {
    const CompileErrorCode code =
        parser.failed() ? parser.errorCode() : CompileErrorCode::EmptyExpression;
    const std::size_t off = parser.failed() ? parser.errorOffset() : 0;
    const std::string msg =
        parser.failed() ? parser.rawErrorMessage() : std::string("empty expression");
    return fail(code, off, msg, parser.errorSymbol());
  }

  std::vector<detail::ExprNode> nodes = parser.takeNodes();
  std::vector<std::string> used = parser.takeUsed();
  const int maxDepth = parser.maxDepthSeen();
  if (stats)
  {
    stats->nodeCount = static_cast<int>(nodes.size());
    stats->maxTreeDepth = maxDepth;
    stats->usedVariables = used;
    stats->canonicalProgram = formatCanonicalProgram(nodes, used, root);
  }
  out.m_nodes = std::move(nodes);
  out.m_used = std::move(used);
  out.m_root = root;
  return out;
}

bool CompiledExpr::isReservedFunctionName(const std::string &name)
{
  return name == "where" || name == "min" || name == "max" || name == "abs"
         || name == "ln" || name == "log10" || name == "sqrt" || name == "exp"
         || name == "pow" || name == "clamp";
}

bool CompiledExpr::evaluate(
    int n, const std::vector<std::pair<std::string, const double *>> &vars,
    double *out, std::string *error) const
{
  if (m_root < 0)
  {
    if (error)
      *error = "invalid (uncompiled) expression";
    return false;
  }
  std::vector<const double *> valueSlots(m_used.size(), nullptr);
  for (const auto &v : vars)
  {
    for (size_t i = 0; i < m_used.size(); ++i)
    {
      if (m_used[i] == v.first)
        valueSlots[i] = v.second;
    }
  }
  for (size_t i = 0; i < valueSlots.size(); ++i)
  {
    if (!valueSlots[i])
    {
      if (error)
        *error = "missing input curve '" + m_used[i] + "'";
      return false;
    }
  }
  for (int i = 0; i < n; ++i)
    out[i] = evalNode(m_nodes, m_root, valueSlots.data(), i);
  return true;
}

} // namespace paleo::curveexpr
