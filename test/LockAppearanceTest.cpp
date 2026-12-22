#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include "LockAppearance.h"

class LockAppearanceTest : public QObject {
  Q_OBJECT

 private slots:
  void readsGlobalAppearance();
  void exposesDefaultWallpaperPaths();
  void detectsUnconfiguredWallpaper();
  void acceptsOnlyReadableImages();
  void storesSessionVideoWithoutChangingGreeterImage();
  void missingRecordedVideoFallsBackToStaticImage();
};

void LockAppearanceTest::readsGlobalAppearance() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString wallpaperPath = directory.filePath(QStringLiteral("wallpaper"));
  QImage wallpaperImage(4, 4, QImage::Format_RGB32);
  wallpaperImage.fill(Qt::red);
  QVERIFY(wallpaperImage.save(wallpaperPath, "PNG"));

  const uint uid = 1000;
  const QString lockOverridePath = directory.filePath(
    QStringLiteral("lock-wallpaper-override"));
  QImage lockOverrideImage(4, 4, QImage::Format_RGB32);
  lockOverrideImage.fill(Qt::blue);
  QVERIFY(lockOverrideImage.save(lockOverridePath, "PNG"));

  const QString statePath = directory.filePath(QStringLiteral("state.conf"));
  QSettings settings(statePath, QSettings::IniFormat);
  settings.setValue(
    QStringLiteral("Lock/CursorTheme"), QStringLiteral("gxde"));
  settings.setValue(QStringLiteral("Lock/Wallpaper"), wallpaperPath);
  settings.sync();

  QCOMPARE(
    LockAppearance::cursorTheme(statePath), QStringLiteral("gxde"));
  QCOMPARE(LockAppearance::wallpaper(statePath), wallpaperPath);
  QVERIFY(LockAppearance::hasConfiguredWallpaper(statePath));
  QCOMPARE(LockAppearance::lockWallpaperOverride(
    uid, directory.path()), lockOverridePath);
  QCOMPARE(LockAppearance::lockWallpaperOverridePath(
    uid, directory.path()), lockOverridePath);
  QVERIFY(QFile::remove(lockOverridePath));
  QCOMPARE(LockAppearance::lockWallpaperOverride(
    uid, directory.path()), QString());
}

void LockAppearanceTest::exposesDefaultWallpaperPaths() {
  QCOMPARE(LockAppearance::gxdeDefaultWallpaper(),
    QStringLiteral("/usr/share/backgrounds/default_background.jpg"));
  QCOMPARE(LockAppearance::ddeLockDefaultWallpaper(),
    QStringLiteral(":/theme/background/default_background.jpg"));
}

void LockAppearanceTest::detectsUnconfiguredWallpaper() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  // state.conf 存在但没有写入 [Lock] Wallpaper
  const QString statePath = directory.filePath(QStringLiteral("state.conf"));
  QSettings settings(statePath, QSettings::IniFormat);
  settings.setValue(
    QStringLiteral("Lock/CursorTheme"), QStringLiteral("gxde"));
  settings.sync();

  QVERIFY(!LockAppearance::hasConfiguredWallpaper(statePath));
  // state.conf 文件不存在时同样视为未配置
  QVERIFY(!LockAppearance::hasConfiguredWallpaper(
    directory.filePath(QStringLiteral("missing.conf"))));

  // ClearWallpaper 写入空值 "Wallpaper="，同样视为未配置
  settings.setValue(QStringLiteral("Lock/Wallpaper"), QString());
  settings.sync();
  QVERIFY(!LockAppearance::hasConfiguredWallpaper(statePath));
}

void LockAppearanceTest::acceptsOnlyReadableImages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imagePath = directory.filePath(QStringLiteral("image.png"));
  QImage image(4, 4, QImage::Format_RGB32);
  image.fill(Qt::red);
  QVERIFY(image.save(imagePath));
  QCOMPARE(LockAppearance::readableImage(imagePath), imagePath);
  QCOMPARE(LockAppearance::readableImage(
    QUrl::fromLocalFile(imagePath).toString()), imagePath);

  const QString textPath = directory.filePath(QStringLiteral("text.png"));
  QFile text(textPath);
  QVERIFY(text.open(QIODevice::WriteOnly));
  QCOMPARE(text.write("image"), 5);
  text.close();
  QCOMPARE(LockAppearance::readableImage(textPath), QString());

  QCOMPARE(LockAppearance::readableImage(
    directory.filePath(QStringLiteral("missing.png"))), QString());
  QCOMPARE(LockAppearance::readableImage(directory.path()), QString());
  QCOMPARE(LockAppearance::readableImage(QString()), QString());
}

void LockAppearanceTest::storesSessionVideoWithoutChangingGreeterImage() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imagePath = directory.filePath(QStringLiteral("source.png"));
  QImage image(8, 8, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QVERIFY(image.save(imagePath));

  const QString videoPath = directory.filePath(QStringLiteral("movie.webm"));
  QFile video(videoPath);
  QVERIFY(video.open(QIODevice::WriteOnly));
  QCOMPARE(video.write(QByteArray::fromHex(
    "1a45dfa39f4286810142f7810142f2810442f381084282847765626d"
    "4287810242858102")), qint64(36));
  video.close();
  QCOMPARE(LockAppearance::wallpaperKind(videoPath),
           LockAppearance::WallpaperKind::Video);

  const uint uid = 1000;
  QVERIFY(LockAppearance::setLockWallpaperOverride(
    uid, imagePath, directory.path()));
  const QString greeterImage =
    LockAppearance::lockWallpaperOverridePath(uid, directory.path());
  QCOMPARE(LockAppearance::lockWallpaperOverride(uid, directory.path()),
           greeterImage);
  QCOMPARE(LockAppearance::wallpaperKind(greeterImage),
           LockAppearance::WallpaperKind::Image);

  // Videos are referenced in place and must not clobber the static image that
  // gxdm uses for the login screen.
  QVERIFY(LockAppearance::setLockWallpaperOverride(
    uid, videoPath, directory.path()));
  QCOMPARE(LockAppearance::lockWallpaperOverride(uid, directory.path()),
           QFileInfo(videoPath).canonicalFilePath());
  QCOMPARE(LockAppearance::wallpaperKind(
    LockAppearance::lockWallpaperOverride(uid, directory.path())),
    LockAppearance::WallpaperKind::Video);
  QCOMPARE(LockAppearance::lockWallpaperGreeterImage(uid, directory.path()),
           greeterImage);
  QCOMPARE(LockAppearance::wallpaperKind(greeterImage),
           LockAppearance::WallpaperKind::Image);

  QVERIFY(LockAppearance::clearLockWallpaperOverride(uid, directory.path()));
  QCOMPARE(LockAppearance::lockWallpaperOverride(uid, directory.path()),
           QString());
  QCOMPARE(LockAppearance::lockWallpaperGreeterImage(uid, directory.path()),
           QString());
}

void LockAppearanceTest::missingRecordedVideoFallsBackToStaticImage() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString imagePath = directory.filePath(QStringLiteral("fallback.png"));
  QImage image(4, 4, QImage::Format_RGB32);
  image.fill(Qt::green);
  QVERIFY(image.save(imagePath));
  const QString videoPath = directory.filePath(QStringLiteral("gone.webm"));
  QFile video(videoPath);
  QVERIFY(video.open(QIODevice::WriteOnly));
  video.write(QByteArray::fromHex(
    "1a45dfa39f4286810142f7810142f2810442f381084282847765626d"
    "4287810242858102"));
  video.close();

  const uint uid = 1000;
  QVERIFY(LockAppearance::setLockWallpaperOverride(
    uid, imagePath, directory.path()));
  const QString greeterImage =
    LockAppearance::lockWallpaperOverridePath(uid, directory.path());
  QVERIFY(LockAppearance::setLockWallpaperOverride(
    uid, videoPath, directory.path()));
  QVERIFY(QFile::remove(videoPath));

  QCOMPARE(LockAppearance::lockWallpaperOverride(uid, directory.path()),
           greeterImage);
  QCOMPARE(LockAppearance::wallpaperKind(
    LockAppearance::lockWallpaperOverride(uid, directory.path())),
    LockAppearance::WallpaperKind::Image);
}

QTEST_GUILESS_MAIN(LockAppearanceTest)
#include "LockAppearanceTest.moc"
