
#include "DetailDialog.h"
#include "Util.h"
#include "SaveFile.h"
#include "render/CallsignXMLRenderer.h"

#include <QCoreApplication>
#include <QScreen>
#include <QVBoxLayout>
#include <QWebEngineNavigationRequest>
#include <QWebEngineSettings>
#include <QWebEngineProfile>
#include <QHeaderView>
#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWidget>

using namespace qrz::render;

DetailDialog::DetailDialog(QWidget *parent) : QMainWindow(parent)
{
	ui.setupUi(this);

	ui.detailTable->setModel(&tableModel);

	ui.imageBrowser->setAttribute(Qt::WA_AlwaysStackOnTop);
	ui.imageBrowser->page()->setBackgroundColor(Qt::transparent);

	connect(ui.imageBrowser->page(), &QWebEnginePage::navigationRequested, this,
			[this](QWebEngineNavigationRequest &request) {
		if (request.navigationType() == QWebEngineNavigationRequest::LinkClickedNavigation)
		{
			request.reject();
			showImagePreview();
		}
	});

	printHandler.setView(&printView);

	connect(&printView, &QWebEngineView::loadFinished, &printHandler, &PrintHandler::printPreview);

	QPageLayout layout(QPageSize::A4, QPageLayout::Portrait, {75, 75, 75, 75});

	connect(&downloadView, &QWebEngineView::loadFinished, this, [this, layout](){
		downloadView.printToPdf([this](const QByteArray &bytes)
								{
									if (bytes.isEmpty())
                                    {
                                        QMessageBox::warning(this, tr("Save failed"),
                                                             tr("The PDF could not be generated."));
                                        return;
                                    }
                                    qrz::saveFileWithDialog(this, bytes,
                                                            tr("%1.pdf").arg(this->callsign.getCall().c_str()),
                                                            tr("PDF files (*.pdf)"));
								}, layout);
	});

	connect(ui.actionSave, &QAction::triggered, this, &DetailDialog::onSavePdfActionTriggered);
	connect(ui.actionPrint, &QAction::triggered, this, &DetailDialog::onPrintActionTriggered);

	/*
	 * This is the magic line, without this the map will appear blank
	 */
	ui.map->setResizeMode(QQuickWidget::SizeRootObjectToView);

	ui.map->setSource(QUrl("qrc:/map.qml"));
	ui.map->show();

	QQuickItem *mapObj = ui.map->rootObject();
	connect(this, SIGNAL(setCenterPosition(QVariant,QVariant)), mapObj, SLOT(setCenterPosition(QVariant,QVariant)));
	connect(this, SIGNAL(addNamedLocationMarker(QVariant,QVariant,QVariant,QVariant)), mapObj, SLOT(addNamedLocationMarker(QVariant,QVariant,QVariant,QVariant)));
	connect(this, SIGNAL(addLocationMarker(QVariant,QVariant)), mapObj, SLOT(addLocationMarker(QVariant,QVariant)));
	connect(this, SIGNAL(setZoom(QVariant)), mapObj, SLOT(setZoom(QVariant)));
	connect(this, SIGNAL(disableCenterAnimation()), mapObj, SLOT(disableCenterAnimation()));
	connect(this, SIGNAL(clearMapItems()), mapObj, SLOT(clearMapItems()));

	emit disableCenterAnimation();
}

void DetailDialog::setCallsign(const Callsign &callsign)
{
	this->callsign = callsign;
	loadCallsign();
}

void DetailDialog::loadCallsign()
{
	ui.callsign->setText(callsign.getCall().c_str());
	ui.formatedName->setText(callsign.getNameFmt().c_str());

	ui.address->setText(callsign.getAddr1().c_str());

	QString formattedAddress2 = tr("%1, %2 %3").arg(callsign.getCity().c_str(),
							 callsign.getState().c_str(),
							 callsign.getZip().c_str());
	ui.cityStateZip->setText(formattedAddress2);

	ui.country->setText(callsign.getCountry().c_str());

	tableModel.setCallsign(callsign);

	ui.detailTable->resizeColumnsToContents();
	ui.detailTable->horizontalHeader()->setStretchLastSection(true);

	clearMapItems();

	if(!callsign.getLat().empty() && !callsign.getLon().empty())
	{
		emit addLocationMarker(std::stof(callsign.getLat()), std::stof(callsign.getLon()));
		emit setZoom(10);
	}
	else
	{
		emit setCenterPosition(39.50, -98.35);
		emit setZoom(4);
	}


	if(!callsign.getImageinfo().empty() && !callsign.getImage().empty())
	{
		const auto source = QString::fromStdString(callsign.getImage()).toHtmlEscaped();
		ui.imageBrowser->setHtml(QStringLiteral(R"html(
<body style="margin:0; text-align:right; overflow:hidden">
<a href="https://preview.invalid/" title="%2" style="cursor:zoom-in">
<img src="%1" style="width:100%; height:100vh; object-fit:contain; object-position:right">
</a>
</body>)html").arg(source, tr("Enlarge image").toHtmlEscaped()));
	}
	else
	{
		ui.imageBrowser->setHtml("");
	}
}

void DetailDialog::showImagePreview()
{
	auto *dialog = new QDialog(nullptr, Qt::Window);
	connect(qApp, &QCoreApplication::aboutToQuit, dialog, &QObject::deleteLater);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->setWindowTitle(tr("%1 image").arg(ui.callsign->text()));
	dialog->resize(QSize(960, 720).boundedTo(screen()->availableGeometry().size() * 0.8));

	auto *layout = new QVBoxLayout(dialog);
	layout->setContentsMargins(0, 0, 0, 0);
	auto *view = new QWebEngineView(dialog);
	layout->addWidget(view);
	view->setHtml(QStringLiteral(R"html(
<body style="margin:0; overflow:hidden; background:#222">
<img src="%1" style="width:100%; height:100vh; object-fit:contain">
</body>)html").arg(QString::fromStdString(callsign.getImage()).toHtmlEscaped()));
	dialog->show();
}

void DetailDialog::onSavePdfActionTriggered()
{
	std::string html = renderHtmlForCallsign();

	downloadView.setHtml(html.c_str());
	downloadView.resize(1024, 750);
}

void DetailDialog::onPrintActionTriggered()
{
	std::string html = renderHtmlForCallsign();

	printView.setHtml(html.c_str());
	printView.resize(1024, 750);
}

std::string DetailDialog::renderHtmlForCallsign()
{
	CallsignXMLRenderer r = CallsignXMLRenderer();
	std::string xml = r.Render({callsign});

	QFile xslFile(":/resources/callsign-detail.xsl");

	if (!xslFile.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		qDebug() << "Unable to open XSL file";
		return "";
	}

	QTextStream in(&xslFile);
	QString xsl = in.readAll();

	xslFile.close();

	std::string out = transformXMLWithXSLT(xml, xsl.toStdString());

	return out;
}