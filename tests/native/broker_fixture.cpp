#include "core.h"
#include "broker.h"
#include <QCoreApplication>
#include <QDir>
// Dedicated test executable, never included in installer payloads. Its native
// callback represents explicitly approved fixture input, not interactive UI proof.
int main(int argc,char **argv) {
 QCoreApplication app(argc,argv);
 if(app.arguments().size()!=3||app.arguments()[2]!="--approved-test-fixture"||!QDir(app.arguments()[1]).isAbsolute()) return 2;
 try {
  companion::Core core(app.arguments()[1]+"/operations.sqlite"); core.enableProject("fixture","https://example.com/project"); companion::Broker broker(core);
  broker.attachReviewConsumer([&]{for(const auto &row:broker.pendingRequests()) {auto item=row.toObject(); if(item["state"]!="pending") continue; auto request=broker.pendingRequest(item["projectId"].toString(),item["requestId"].toString()); auto review=core.review(request); core.accept(request,review); core.execute(request); broker.resolve(item["projectId"].toString(),item["requestId"].toString());}});
  if(!broker.start()) return 3; return app.exec();
 } catch(...) { return 4; }
}
