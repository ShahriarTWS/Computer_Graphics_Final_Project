# A Day in the Life of a CSE Student: A 2D Animated Short Film Using C++ and OpenGL (GLUT)

- **Name:** MD. SHAHRIAR NAZIM JOY
- **Student ID:** 242311236
- **Section:** F

---

## Project Description

### What it is and the problem it solves

This project is a 2D animated short film written in C++ with OpenGL and GLUT. It follows a Computer Science and Engineering student at Varendra University, Rajshahi, Bangladesh, from a 7:00 AM sunrise to a night-time deadline-stress finale. The 17 scenes cover the alarm, washroom, packing the bag, a rickshaw ride, campus, class, lunch, rest and study.

It shows how a complete animated story can be built from basic graphics primitives, with no image files and no game engine. The story also shows the daily pressure of student life.

### How it was built

- **Tools:** C++, OpenGL and GLUT only. A virtual 1000x600 canvas (`gluOrtho2D`), polygons, circles and lines, `glPushMatrix`/`glPopMatrix` transforms and GLUT bitmap fonts for text.
- **Scene manager:** A global `currentScene` and `sceneTimer` drive a table of 17 scenes with durations. `glutTimerFunc` calls `glutPostRedisplay()` to animate, scenes fade in and out, and after the last scene the film resets and loops to the sunrise.
- **Characters:** Jointed 2D figures with thigh, knee, arm and head poses and a shared look system. The hero has dark messy hair, a cream hoodie, blue-grey jeans, white sneakers and a grey backpack. The classmates, teacher and rickshaw driver have their own looks.
- **Animation details:** Two-bone inverse kinematics keeps the rickshaw puller's feet on the pedals, the toothbrush and tap are timed to the character at the basin, and shading and shadows are drawn from code.
- **Local setting:** Red-brick university gate and building, a mosque, the Bangladeshi flag, rickshaws, CNG auto-rickshaws and buses.
- **Cinematic touches:** Letterbox bars, a scene caption and an "n / 17" counter.
- **Code layout:** Modular headers plus a single-file `main.cpp`.

### How a user interacts with it

It is a passive film. The user runs the program, it starts playing at once and loops forever. There are no keyboard, mouse, pause or skip controls. The window can be resized and keeps its aspect ratio.

### Demo Video (Watch the video on YouTube)

[![YouTube video](https://img.youtube.com/vi/lP-4QTCC05E/hqdefault.jpg)](https://www.youtube.com/watch?v=lP-4QTCC05E)

**▶ [Watch the video on YouTube](https://www.youtube.com/watch?v=lP-4QTCC05E)** (Ctrl + click to open in a new tab)

## Screenshots of the Output

![Figure 1](screenshots/fig1_sunrise.png)
**Figure 1:** Scene 1 - sunrise over Rajshahi with the mosque and title.

![Figure 2](screenshots/fig2_alarm.png)
**Figure 2:** Scene 2 - bedroom, the alarm rings and the student wakes up.

![Figure 3](screenshots/fig3_washroom.png)
**Figure 3:** Scene 4 - washroom, brushing teeth at the basin beside the tap.

![Figure 4](screenshots/fig4_rickshaw.png)
**Figure 4:** Scene 6 - rickshaw ride with the puller's feet on the pedals.

![Figure 5](screenshots/fig5_campus.png)
**Figure 5:** Scene 7 - Varendra University gate and campus.

![Figure 6](screenshots/fig6_classroom.png)
**Figure 6:** Scene 9 - entering the classroom (Room 503).

![Figure 7](screenshots/fig7_teacher.png)
**Figure 7:** Scene 10 - the teacher announces the course topic at the board.

![Figure 8](screenshots/fig8_lunch.png)
**Figure 8:** Scene 14 - lunch at home.

![Figure 9](screenshots/fig9_study.png)
**Figure 9:** Scene 16 - evening study, typing on the laptop.

![Figure 10](screenshots/fig10_finale.png)
**Figure 10:** Scene 17 - night finale, stressed at the laptop with deadlines orbiting.

**▶ [Watch the video on YouTube](https://www.youtube.com/watch?v=lP-4QTCC05E)** (Ctrl + click to open in a new tab)
