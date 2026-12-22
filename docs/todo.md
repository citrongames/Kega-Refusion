# TODO — идеи для Kega Refusion

## Периферия и сервисы Mega Drive

Идеи отложены. Приоритеты и сроки пока не определены.

- [ ] **Micomsoft XE-1AP** — подключить существующий в ядре аналоговый контроллер к интерфейсу эмулятора. Дать отдельно назначать стик и рычаг тяги. При прямой проверке ядра After Burner II и Galaxy Force II реагировали на горизонтальное отклонение стика и изменение тяги. В Super Monaco GP II проверить руление рычагом. [Режимы и раскладки в MAME](https://wiki.mamedev.org/index.php/Driver%3ADempa_Micom_Soft_Analog/Digital_Intelligent_Controller_System).
- [ ] **Sega Activator** — связать имеющийся в ядре протокол с управлением. Показать восьмиугольник с верхней и нижней зонами каждого сектора. Начать с Eternal Champions, затем проверить Greatest Heavyweights и Streets of Rage 3. [Интервью с разработчиком](https://www.sega-16.com/2007/08/interview-steven-lashower/).
- [ ] **Miracle Piano** — изучить обмен с клавиатурой через второй порт в The Miracle Piano Teaching System. Рассмотреть экранные клавиши и MIDI. Отдельно выяснить, какие звуки воспроизводит сам инструмент. [Руководство для Genesis](https://pianoeducation.org/SEGA%20Miracle%20User%20Guide.pdf#page=15).
- [ ] **Sega VR** — проверить протокол шлема через второй порт на Nuclear Rush. Рассмотреть управление поворотом и наклоном головы мышью или стиком и раздельный вывод для каждого глаза. [Разбор VGHF](https://gamehistory.org/segavr/) и [реализация в DGen](https://github.com/DickBlackshack/SegaVR-DGenSDL).
- [ ] **Mega Modem** — изучить прямое соединение двух консолей через порт EXT и возможность переиспользовать инфраструктуру Link Cable и лобби. Для проверки взять Tel-Tel Mahjong, Tel-Tel Stadium, CyberBall и Advanced Daisenryaku. [Игры с поддержкой EXT](https://consolemods.org/wiki/Genesis:EXT_Port_Information).
- [ ] **Sega Channel (США)** — изучить адаптер и воспроизведение передачи из локального образа IMG. Проверить загрузку оригинального меню и запуск выбранной игры из него. [Архив VGHF](https://gamehistory.org/segachannel/), [реализация в MAME](https://github.com/mamedev/mame/commit/14bc9a659667136262e91da60fdf47a35a913138) и [заметки по ядру](compatibility-watch.md).
