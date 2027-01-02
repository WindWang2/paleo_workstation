// 层：数据
// io 角色：解析
// PR-2.4：自 dlisparser.cpp 析出——EFLR 通用机器（Set → 模板 → 对象）。函数体逐字搬迁。
#include "dlisparser_internal.h"

namespace paleo::dlis_detail
{

  // EFLR 通用机器：Set → 模板 → 对象。结构解析不了 → false（error 给因）。
  paleo::VoidResult parseEflr(const uchar *data, int size, ElSet &out)
  {
    DlisCur c{ data, data + size, false };
    const uchar desc = c.u8();
    if (c.bad)
    {
      return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR 空 body"));
    }
    const int role = desc & 0xE0;
    if (role != 0xE0 && role != 0xC0 && role != 0xA0)
    {
      return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR 首组件不是 Set（descriptor 0x%1）")
                     .arg(desc, 2, 16, QLatin1Char('0')));
    }
    out.redundant = (role == 0xA0);
    if (desc & 0x10)
      out.type = c.ident();
    if (!c.bad && (desc & 0x08))
      out.name = c.obname();
    if (c.bad)
    {
      return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR Set 头截断/非法"));
    }
    if (out.type.isEmpty() && !(role == 0xA0))
    {
      // RP66：Set Type 必须显式非空（冗余集可空并按唯一同型回指）
      return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR Set Type 缺失"));
    }

    // 读一个属性组件（模板态或对象态）。absent=true 表示 ABSATR。
    auto readAttr = [&c](ElAttr &attr, bool *absent, QString *err) -> bool
    {
      *absent = false;
      const uchar d = c.u8();
      if (c.bad) { *err = QCoreApplication::translate("DlisParser", "组件描述符越界"); return false; }
      const int r = d & 0xE0;
      if (r == 0x00) { *absent = true; return true; } // ABSATR：无特征
      if (r != 0x20 && r != 0x40)
      {
        *err = QCoreApplication::translate("DlisParser", "期待属性组件，得到 role 0x%1")
                   .arg(r, 2, 16, QLatin1Char('0'));
        return false;
      }
      attr.invariant = (r == 0x40);
      if (d & 0x10) attr.label = c.ident();
      if (!c.bad && (d & 0x08)) attr.count = c.uvari();
      if (!c.bad && (d & 0x04)) attr.repc = int(c.u8());
      if (!c.bad && (d & 0x02)) attr.units = c.ident();
      if (c.bad) { *err = QCoreApplication::translate("DlisParser", "属性特征序列截断"); return false; }
      if (attr.repc < 0 || attr.repc > RepUnits)
      {
        *err = QCoreApplication::translate("DlisParser", "属性 %1 表示码 %2 越界")
                   .arg(attr.label.isEmpty()
                            ? QCoreApplication::translate("DlisParser", "<模板>")
                            : attr.label)
                   .arg(attr.repc);
        return false;
      }
      if (d & 0x01)
      {
        // Value：count 个 repc 元素
        const int fixed = fixedRepSize(attr.repc);
        for (qint64 i = 0; i < attr.count && !c.bad; ++i)
        {
          if (fixed > 0)
          {
            if (numericRep(attr.repc))
            {
              if (attr.value.kind != ElValue::NumList &&
                  attr.value.kind != ElValue::Num)
              {
                attr.value.kind = attr.count > 1 ? ElValue::NumList : ElValue::Num;
              }
              const double v = readNumeric(c, attr.repc);
              if (attr.count > 1)
                attr.value.numList.append(v);
              else
                attr.value.num = v;
            }
            else
            {
              // DTIME / CSINGL / CDOUBL：结构有效但无标量语义 → Opaque
              attr.value.kind = ElValue::Opaque;
              c.skip(fixed);
            }
          }
          else if (attr.repc == RepIdent || attr.repc == RepAscii ||
                   attr.repc == RepUnits)
          {
            const QString s = attr.repc == RepAscii ? c.asciiString() : c.ident();
            if (attr.value.kind == ElValue::Empty)
              attr.value.kind = ElValue::Str;
            if (attr.count > 1 && attr.value.kind == ElValue::Str)
              attr.value.str += QStringLiteral(" ");
            attr.value.str += s;
          }
          else if (attr.repc == RepObname)
          {
            const DlisParser::Obname o = c.obname();
            attr.value.kind = ElValue::ObList;
            attr.value.obList.append(o);
            if (attr.count == 1)
              attr.value.ob = o;
          }
          else if (attr.repc == RepObjref)
          {
            c.ident(); // 引用类型名（本读面不消费）
            const DlisParser::Obname o = c.obname();
            attr.value.kind = ElValue::ObList;
            attr.value.obList.append(o);
            if (attr.count == 1)
              attr.value.ob = o;
          }
          else if (attr.repc == RepAttref)
          {
            c.ident();
            c.obname();
            c.ident();
            attr.value.kind = ElValue::Opaque;
          }
          else if (attr.repc == RepUvari || attr.repc == RepOrigin)
          {
            const double v = double(c.uvari());
            if (attr.value.kind != ElValue::NumList &&
                attr.value.kind != ElValue::Num)
              attr.value.kind = attr.count > 1 ? ElValue::NumList : ElValue::Num;
            if (attr.count > 1)
              attr.value.numList.append(v);
            else
              attr.value.num = v;
          }
          else
          {
            *err = QCoreApplication::translate("DlisParser", "属性 %1 表示码 %2 无法解码")
                       .arg(attr.label).arg(attr.repc);
            return false;
          }
        }
        if (c.bad)
        {
          *err = QCoreApplication::translate("DlisParser", "属性 %1 值序列截断").arg(attr.label);
          return false;
        }
      }
      return true;
    };

    // 模板：读到 OBJECT 为止
    bool inTemplate = true;
    ElObject current;
    while (c.left() > 0 && !c.bad)
    {
      if (inTemplate)
      {
        const uchar d = *c.p;
        if ((d & 0xE0) == 0x60) // OBJECT
        {
          c.u8();
          current = ElObject{};
          if (d & 0x10)
            current.name = c.obname();
          if (c.bad)
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "对象名截断"));
          }
          inTemplate = false;
          continue;
        }
        ElAttr attr;
        bool absent = false;
        QString err;
        if (!readAttr(attr, &absent, &err))
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), err);
        }
        if (absent)
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "模板中出现 ABSATR（非法）"));
        }
        out.tmpl.append(attr);
      }
      else
      {
        const uchar d = *c.p;
        if ((d & 0xE0) == 0xE0 || (d & 0xE0) == 0xC0 || (d & 0xE0) == 0xA0)
        {
          // EFLR 模板语义只允许单 Set——行区出现 Set 族描述符说明流已错位
          //（损坏文件一位翻转即可造出）。内层 break 不消费该字节，若不就地
          // 拒绝，外层 while 会对同一字节无限空转（原「第二 Set」守卫在循环
          // 外不可达）。畸形输入如实报错，不挂起。
          return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR 中途出现第二个 Set 组件"));
        }
        if ((d & 0xE0) == 0x60)
        {
          out.objects.append(current);
          current = ElObject{};
          c.u8();
          if (d & 0x10)
            current.name = c.obname();
          if (c.bad)
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "对象名截断"));
          }
          continue;
        }
        // 对象行属性：按模板列序落位；缺尾 = 用模板默认（复制模板值）
        int col = 0;
        bool rowDone = false;
        while (!rowDone && c.left() > 0 && !c.bad)
        {
          const uchar ad = *c.p;
          if ((ad & 0xE0) == 0x60 || (ad & 0xE0) == 0xE0 || (ad & 0xE0) == 0xC0 ||
              (ad & 0xE0) == 0xA0)
            break; // 下一对象 / 下一 Set
          // RP66：模板不变列（INVATR）的值只在模板里出现，对象行不携带——
          // 不跳过就会把其后每个可变列整体左移一格（合法 DLIS 元数据错位）。
          // 先把这些列按模板值落位，再对对象行的下一个属性。
          while (col < out.tmpl.size() && out.tmpl.at(col).invariant)
          {
            current.attrs.append(out.tmpl.at(col));
            ++col;
          }
          if (col >= out.tmpl.size())
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "对象 %1 属性数超出模板列数")
                           .arg(current.name.id));
          }
          ElAttr attr = out.tmpl.at(col); // 继承模板默认
          attr.invariant = false;
          bool absent = false;
          QString err;
          if (!readAttr(attr, &absent, &err))
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), err);
          }
          if (absent)
            attr.absent = true;
          if (attr.invariant)
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "对象行出现 INVATR（非法）"));
          }
          current.attrs.append(attr);
          ++col;
        }
        if (c.bad)
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "对象 %1 属性序列截断")
                         .arg(current.name.id));
        }
        // 模板不变列 + 缺尾列补默认（不变列在模板里已有值，逐列对齐）
        for (int rest = current.attrs.size(); rest < out.tmpl.size(); ++rest)
          current.attrs.append(out.tmpl.at(rest));
        rowDone = true;
      }
    }
    if (c.bad)
    {
      return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR 组件流截断"));
    }
    if (c.left() > 0 && !inTemplate)
    {
      // 上面行循环因下一 Set 组件跳出而停——单 EFLR 只允许一个 Set
      const uchar d = *c.p;
      if ((d & 0xE0) == 0xE0 || (d & 0xE0) == 0xC0 || (d & 0xE0) == 0xA0)
      {
        return paleo::VoidResult::error(QStringLiteral("dlis.eflr_error"), QCoreApplication::translate("DlisParser", "EFLR 内出现第二个 Set 组件"));
      }
    }
    if (!inTemplate)
      out.objects.append(current); // 最后一个对象（行尾缺列已补模板默认）
    return paleo::VoidResult::ok({});
  }

} // namespace paleo::dlis_detail
