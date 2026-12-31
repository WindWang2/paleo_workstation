// 层：视图
// layoutdesignershell_embed — PaleoLayoutDesignerShell 可嵌入 DockHost 的部件模式实现。
#include "layoutdesignershell.h"

#include <QCloseEvent>
#include <QSizePolicy>

void PaleoLayoutDesignerShell::setEmbeddedMode( bool embedded )
{
  if ( m_embedded == embedded )
    return;
  m_embedded = embedded;
  const Qt::WindowFlags baseFlags = windowFlags() & ~Qt::WindowType_Mask;
  if ( m_embedded )
  {
    setWindowFlags( baseFlags | Qt::Widget );
    setModal( false );
    setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Expanding );
  }
  else
  {
    setWindowFlags( baseFlags | Qt::Dialog );
  }
}

PaleoLayoutDesignerShell *PaleoLayoutDesignerShell::createEmbedded( QgsLayout *layout, QWidget *parent )
{
  auto *shell = new PaleoLayoutDesignerShell( layout, parent );
  shell->setEmbeddedMode( true );
  return shell;
}

void PaleoLayoutDesignerShell::reject()
{
  if ( m_embedded )
    return;
  QDialog::reject();
}

void PaleoLayoutDesignerShell::closeEvent( QCloseEvent *event )
{
  if ( m_embedded )
  {
    if ( event )
      event->ignore();
    emit embeddedCloseRequested();
    return;
  }
  QDialog::closeEvent( event );
}
