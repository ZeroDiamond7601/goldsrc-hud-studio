#include "window.h"
#include "hud.h"
#include "version.h"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char **argv)
{
    hud::prepareQtFonts();
    QApplication app(argc, argv);
    app.setOrganizationName("GoldSrcHud");
    app.setApplicationName(hud::productName);
    app.setApplicationVersion(hud::productVersion);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("file", "Open a GoldSrc v10 .mdl or a .hudproj project.", "[file]");
    parser.process(app);
    HudWindow window;
    if (!parser.positionalArguments().isEmpty())
        window.openModel(parser.positionalArguments().front());
    window.show();
    return app.exec();
}
