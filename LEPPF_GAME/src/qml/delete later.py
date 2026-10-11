import cv2
import numpy as np
import tkinter as tk
from tkinter import filedialog, messagebox
from PIL import Image, ImageTk


class ScramblerApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Acoustic Scrambler z^n")
        self.root.geometry("1100x850")
        self.root.configure(bg="#0a0a0a")

        self.original_img = None
        self.processed_img = None
        self.file_path = None

        # --- UI Panel ---
        self.ctrl_panel = tk.Frame(root, bg="#151515", padx=15, pady=15, highlightbackground="#333",
                                   highlightthickness=1)
        self.ctrl_panel.pack(side=tk.LEFT, fill=tk.Y)

        tk.Label(self.ctrl_panel, text="ENGINE CONTROL", bg="#151515", fg="#00f2ff", font=("Courier", 12, "bold")).pack(
            pady=(0, 20))

        tk.Button(self.ctrl_panel, text="IMPORT IMAGE", command=self.load_image, bg="#333", fg="white", relief=tk.FLAT,
                  height=2).pack(fill=tk.X, pady=5)

        tk.Label(self.ctrl_panel, text="TRANSFORM POWER (n)", bg="#151515", fg="#888", font=("Arial", 9)).pack(
            pady=(20, 0))

        # Slider -10 to 10
        self.n_slider = tk.Scale(self.ctrl_panel, from_=-10.0, to=10.0, resolution=0.01, orient=tk.HORIZONTAL,
                                 command=self.sync_from_slider, bg="#151515", fg="#00f2ff",
                                 highlightthickness=0, troughcolor="#333", activebackground="#00f2ff")
        self.n_slider.set(1.0)
        self.n_slider.pack(fill=tk.X, pady=5)

        # Precise Entry Field
        self.n_var = tk.StringVar(value="1.0")
        self.n_entry = tk.Entry(self.ctrl_panel, textvariable=self.n_var, justify='center', bg="#000", fg="#00f2ff",
                                insertbackground="white", font=("Courier", 12))
        self.n_entry.pack(fill=tk.X, pady=5)
        self.n_var.trace_add("write", self.sync_from_entry)

        tk.Button(self.ctrl_panel, text="EXPORT PNG", command=self.save_image, bg="#00f2ff", fg="black",
                  font=("Arial", 10, "bold"), relief=tk.FLAT, height=2).pack(fill=tk.X, pady=30)

        # --- Display Area ---
        self.display_container = tk.Frame(root, bg="#000")
        self.display_container.pack(expand=True, fill=tk.BOTH)
        self.canvas = tk.Label(self.display_container, bg="#000")
        self.canvas.pack(expand=True)

    def sync_from_slider(self, val):
        # Update entry without triggering its trace
        self.n_var.set(val)
        self.update_transform()

    def sync_from_entry(self, *args):
        try:
            val = float(self.n_var.get())
            # Update slider without triggering command again
            self.n_slider.set(val)
            self.update_transform()
        except ValueError:
            pass  # Wait for valid number

    def load_image(self):
        self.file_path = filedialog.askopenfilename(filetypes=[("Images", "*.jpg *.jpeg *.png *.bmp")])
        if self.file_path:
            self.original_img = cv2.imread(self.file_path)
            self.update_transform()

    def update_transform(self):
        if self.original_img is None: return

        try:
            n = float(self.n_var.get())
        except:
            return

        if n == 0: n = 0.0001  # Prevent zero-power collapse

        h, w = self.original_img.shape[:2]
        y, x = np.indices((h, w))

        # Center coordinates
        norm_x = (x - w / 2) / (w / 2)
        norm_y = (y - h / 2) / (h / 2)

        r = np.sqrt(norm_x ** 2 + norm_y ** 2)
        theta = np.arctan2(norm_y, norm_x)

        # z^n math
        r_new = np.power(r, n)
        theta_new = theta * n

        # Map back to pixels
        map_x = r_new * np.cos(theta_new)
        map_y = r_new * np.sin(theta_new)

        # Rescale
        map_x = ((map_x + 1) / 2 * w).astype(np.float32)
        map_y = ((map_y + 1) / 2 * h).astype(np.float32)

        self.processed_img = cv2.remap(self.original_img, map_x, map_y,
                                       cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT,
                                       borderValue=(255, 255, 255))

        self.display_image(self.processed_img)

    def display_image(self, img):
        h, w = img.shape[:2]
        # Calculate fit
        max_w, max_h = 800, 750
        scaling = min(max_w / w, max_h / h)
        new_w, new_h = int(w * scaling), int(h * scaling)

        preview = cv2.resize(img, (new_w, new_h))
        preview = cv2.cvtColor(preview, cv2.COLOR_BGR2RGB)
        img_tk = ImageTk.PhotoImage(Image.fromarray(preview))
        self.canvas.config(image=img_tk)
        self.canvas.image = img_tk

    def save_image(self):
        if self.processed_img is None: return
        path = filedialog.asksaveasfilename(defaultextension=".png",
                                            filetypes=[("PNG", "*.png")])
        if path:
            cv2.imwrite(path, self.processed_img)
            messagebox.showinfo("System", "Export Complete.")


if __name__ == "__main__":
    root = tk.Tk()
    app = ScramblerApp(root)
    root.mainloop()