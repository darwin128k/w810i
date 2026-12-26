#include "w810i/message.h"
#include <string.h>

static const char codes[LANG_COUNT][3] = {[LANG_EN] = "en", [LANG_DE] = "de", [LANG_FR] = "fr", [LANG_TR] = "tr", [LANG_RU] = "ru"};

/* Порядок столбцов — как в Language. */
static const char *const texts[MSG_COUNT][LANG_COUNT] = {
    [MSG_NONE] = {"", "", "", "", ""},
    [MSG_ACT_SAVE] = {"Save", "Speichern", "Enregistrer", "Kaydet", "Сохранить"},
    [MSG_ACT_FILES] = {"Files on the phone and card", "Dateien auf Telefon und Karte", "Fichiers du téléphone et de la carte",
                       "Telefon ve karttaki dosyalar", "Файлы телефона и карты"},
    [MSG_ACT_PLAY] = {"Play / pause", "Wiedergabe / Pause", "Lecture / pause", "Oynat / duraklat", "Пуск / пауза"},
    [MSG_ACT_POWER] = {"Power key", "Ein/Aus-Taste", "Touche marche/arrêt", "Güç tuşu", "Кнопка питания"},
    [MSG_ACT_TOP] = {"Always on top", "Immer im Vordergrund", "Toujours visible", "Her zaman üstte", "Поверх всех окон"},
    [MSG_ACT_MINIMIZE] = {"Minimize", "Minimieren", "Réduire", "Simge durumuna küçült", "Свернуть"},
    [MSG_ACT_CLOSE] = {"Close", "Schließen", "Fermer", "Kapat", "Закрыть"},
    [MSG_ACT_DISCARD] = {"Close without saving", "Schließen ohne Speichern", "Fermer sans enregistrer",
                         "Kaydetmeden kapat", "Закрыть без сохранения"},

    [MSG_KEY_ACTIVITY] = {"Activity menu", "Aktivitätsmenü", "Menu d’activités", "Etkinlik menüsü", "Меню действий"},
    [MSG_KEY_SELECT] = {"Select", "Auswählen", "Sélectionner", "Seç", "Выбор"},
    [MSG_KEY_POWER] = {"Power", "Ein/Aus", "Marche/arrêt", "Güç", "Питание"},
    [MSG_KEY_CAMERA] = {"Camera", "Kamera", "Appareil photo", "Kamera", "Камера"},
    [MSG_KEY_VOLUME_UP] = {"Volume +", "Lautstärke +", "Volume +", "Ses +", "Громкость +"},
    [MSG_KEY_VOLUME_DOWN] = {"Volume −", "Lautstärke −", "Volume −", "Ses −", "Громкость −"},
    [MSG_KEY_SOFT_LEFT] = {"Left key", "Linke Taste", "Touche gauche", "Sol tuş", "Левая"},
    [MSG_KEY_BACK] = {"Back", "Zurück", "Retour", "Geri", "Назад"},
    [MSG_KEY_SOFT_RIGHT] = {"Right key", "Rechte Taste", "Touche droite", "Sağ tuş", "Правая"},
    [MSG_KEY_UP] = {"Up", "Nach oben", "Haut", "Yukarı", "Вверх"},
    [MSG_KEY_DOWN] = {"Down", "Nach unten", "Bas", "Aşağı", "Вниз"},
    [MSG_KEY_LEFT] = {"Left", "Nach links", "Gauche", "Sol", "Влево"},
    [MSG_KEY_RIGHT] = {"Right", "Nach rechts", "Droite", "Sağ", "Вправо"},

    [MSG_FILES_CONNECTING] = {"connecting the phone to the computer…", "Telefon wird mit dem Computer verbunden…",
                              "connexion du téléphone à l’ordinateur…", "telefon bilgisayara bağlanıyor…",
                              "подключаю телефон к компьютеру…"},
    [MSG_FILES_OPEN] = {"The phone and card folders are open. Copy your files, then click the phone screen.",
                        "Telefon- und Kartenordner sind geöffnet. Dateien kopieren, dann auf das Telefondisplay klicken.",
                        "Les dossiers du téléphone et de la carte sont ouverts. Copiez vos fichiers, puis cliquez sur l’écran du téléphone.",
                        "Telefon ve kart klasörleri açık. Dosyaları kopyalayın, sonra telefon ekranına tıklayın.",
                        "Папки телефона и карты открыты. Скопируйте файлы, затем нажмите на экран телефона."},
    [MSG_FILES_FAILED] = {"Could not open the phone folders. Click the phone screen.",
                          "Telefonordner konnten nicht geöffnet werden. Auf das Telefondisplay klicken.",
                          "Impossible d’ouvrir les dossiers du téléphone. Cliquez sur l’écran du téléphone.",
                          "Telefon klasörleri açılamadı. Telefon ekranına tıklayın.",
                          "Не удалось открыть папки телефона. Нажмите на экран телефона."},
    [MSG_FILES_WRITING] = {"writing the files to the phone…", "Dateien werden auf das Telefon geschrieben…",
                           "écriture des fichiers sur le téléphone…", "dosyalar telefona yazılıyor…",
                           "дописываю файлы в телефон…"},
    [MSG_FILES_LEAVING] = {"disconnecting the phone…", "Telefon wird getrennt…", "déconnexion du téléphone…",
                           "telefon ayrılıyor…", "отключаю телефон от компьютера…"},
    [MSG_FILES_BUSY] = {"Close the files opened from the phone and click its screen again.",
                        "Vom Telefon geöffnete Dateien schließen und erneut auf das Display klicken.",
                        "Fermez les fichiers ouverts depuis le téléphone et cliquez à nouveau sur son écran.",
                        "Telefondan açılan dosyaları kapatıp ekrana yeniden tıklayın.",
                        "Закройте файлы, открытые с телефона, и нажмите на его экран ещё раз."},
    [MSG_STARTING] = {"starting…", "wird gestartet…", "démarrage…", "açılıyor…", "включается…"},
    [MSG_SAVING] = {"saving the phone memory…", "Telefonspeicher wird gesichert…", "enregistrement de la mémoire du téléphone…",
                    "telefon hafızası kaydediliyor…", "сохраняю память телефона…"},
    [MSG_SAVED] = {"phone memory saved", "Telefonspeicher gesichert", "mémoire du téléphone enregistrée",
                   "telefon hafızası kaydedildi", "память телефона сохранена"},

    [MSG_SAVE_FAILED] = {"phone memory NOT saved", "Telefonspeicher NICHT gesichert", "mémoire du téléphone NON enregistrée",
                         "telefon hafızası KAYDEDİLMEDİ", "память телефона НЕ сохранена"},
    [MSG_STOPPED] = {"the phone has stopped", "das Telefon wurde angehalten", "le téléphone s’est arrêté", "telefon durdu",
                     "телефон остановился"},
    [MSG_BAD_REPLY] = {"error in the emulator", "Fehler im Emulator", "erreur de l’émulateur", "emülatör hatası",
                       "ошибка в эмуляторе"},
    [MSG_EXITED] = {"the emulator has quit, see the log", "der Emulator wurde beendet, siehe Protokoll",
                    "l’émulateur s’est fermé, voir le journal", "emülatör kapandı, günlüğe bakın",
                    "эмулятор завершился, подробности в журнале"},
    [MSG_NO_PHONE] = {"no such phone, or the emulator folder is unavailable",
                      "kein solches Telefon oder Emulatorordner nicht verfügbar",
                      "téléphone introuvable ou dossier de l’émulateur inaccessible",
                      "böyle bir telefon yok veya emülatör klasörüne ulaşılamıyor",
                      "нет такого телефона или недоступна папка эмулятора"},
    [MSG_BAD_PROFILE] = {"the phone profile is damaged", "das Telefonprofil ist beschädigt", "le profil du téléphone est endommagé",
                         "telefon profili bozuk", "профиль телефона повреждён"},
    [MSG_NO_FOLDER] = {"could not prepare the start folder", "Startordner konnte nicht vorbereitet werden",
                       "impossible de préparer le dossier de démarrage", "başlatma klasörü hazırlanamadı",
                       "не удалось подготовить папку запуска"},
    [MSG_NO_EMULATOR] = {"could not start the emulator", "Emulator konnte nicht gestartet werden",
                         "impossible de démarrer l’émulateur", "emülatör başlatılamadı", "не удалось запустить эмулятор"},
    [MSG_NO_SOUND] = {"could not open the sound channel", "Tonkanal konnte nicht geöffnet werden",
                      "impossible d’ouvrir le canal audio", "ses kanalı açılamadı", "не удалось открыть канал звука"},
    [MSG_NO_KEYPAD] = {"the emulator has no keypad", "der Emulator hat keine Tastatur", "l’émulateur n’a pas de clavier",
                       "emülatörde tuş takımı yok", "в эмуляторе нет клавиатуры"},
    [MSG_NO_USB] = {"no virtual USB port in Linux (vhci-hcd module)", "kein virtueller USB-Anschluss in Linux (Modul vhci-hcd)",
                    "pas de port USB virtuel sous Linux (module vhci-hcd)", "Linux’ta sanal USB bağlantı noktası yok (vhci-hcd modülü)",
                    "в Linux нет виртуального порта USB (модуль vhci-hcd)"},
};

Language language_by_code(const char *code)
{
    for (int i = 0; i < LANG_COUNT; i++) { if (!strcmp(codes[i], code)) { return (Language)i; } }
    return LANG_EN;
}
const char *message_text(Language language, Message message) { return texts[message][language]; }
bool message_is_fatal(Message message) { return message >= MSG_STOPPED; }
