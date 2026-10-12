#include "core.h"
#include "broker.h"
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QCommandLineParser>
int main(int argc,char **argv) {
 QCoreApplication app(argc,argv); app.setOrganizationName("MaterialCompanion"); app.setApplicationName("Material Companion");
 try {
  QCommandLineParser parser; parser.addOption({"data-root","Use an explicit local operation-store directory.","directory"}); parser.process(app);
  auto root=parser.isSet("data-root")?parser.value("data-root"):QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); if(!QDir(root).isAbsolute()||!QDir().mkpath(root)) return 2;
  companion::Core core(root+"/operations.sqlite"); companion::Broker broker(core);
  // Service-only mode has no native workspace review consumer.
  if(!broker.start()) return 3; return app.exec();
 } catch(...) { return 4; }
}
