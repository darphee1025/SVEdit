#include "app/NameInputDialog.h"

#include "input/TextInputController.h"
#include "input/TextInputEdit.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QShowEvent>
#include <QVBoxLayout>

namespace svedit {

namespace {

class Dialog : public QDialog {
public:
	Dialog(QWidget *parent, TextInputController *controller, bool builtinInput,
		const QString &title, const QString &label, const QString &initial)
		: QDialog(parent) {
		setWindowTitle(title);
		setModal(true);
		auto *layout = new QVBoxLayout(this);
		layout->addWidget(new QLabel(label, this));

		m_edit = new TextInputEdit(this);
		m_edit->setInputController(controller);
		m_edit->setBuiltinInputEnabled(builtinInput);
		m_edit->setText(initial);
		m_edit->selectAll();
		layout->addWidget(m_edit);

		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
		layout->addWidget(buttons);
		connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
		resize(380, sizeHint().height());
	}

	QString value() const { return m_edit->text().trimmed(); }

protected:
	void showEvent(QShowEvent *event) override {
		QDialog::showEvent(event);
		m_edit->setFocus();
	}

private:
	TextInputEdit *m_edit = nullptr;
};

} // namespace

QString NameInputDialog::getText(QWidget *parent, TextInputController *controller, bool builtinInput,
	const QString &title, const QString &label, const QString &initial, bool *accepted) {
	Dialog dialog(parent, controller, builtinInput, title, label, initial);
	if (dialog.exec() != QDialog::Accepted) {
		if (accepted)
			*accepted = false;
		return {};
	}
	if (accepted)
		*accepted = true;
	return dialog.value();
}

} // namespace svedit
